/**
 * @file firedodo_d3d12_rtx_dxr_raytracing.cpp
 * @brief DXR acceleration structures (BLAS/TLAS/compaction), bindless RT dispatch, and async DXR compute (M5).
 */

#include "llviewerprecompiledheaders.h"
#include "llappviewer.h"
#include "llframetimer.h"
#include "firedodo_render_bridge_internal.h"
#include "firedodo_d3d12_render_packet_internal.h"
#include "firedodo_d3d12_render_thread_internal.h"
#include "firedodo_d3d12_debug_text_atlas.h"
#include "firedodo_dxr_static_arena_policy.h"
#include "firedodo_d3d12_dxr_alpha_policy_internal.h"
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
#include "firedodo_d3d12_rtx_dxr_raytracing_internal.h"
#include "firedodo_d3d12_rtx_dxr_bvh_internal.h"

using namespace firedodo_d3d12_rtx;

namespace
{
static std::atomic<bool> sDxrSessionInitFailed{false};

// Wildfire R153 (PT Steg 0) + R154 (PT Steg 2): Dedicated 3-slot DXR GPU timestamp ring measuring
// BLAS/TLAS AS build (queries 0..1), CSDxrBindlessTraceMain ray dispatch (queries 2..3), and
// spatiotemporal ReSTIR DI passes (queries 4..5) on either Direct or Async Compute.
struct DxrGpuTimestampRing
{
    static constexpr U32 kSlotCount = 3u;
    static constexpr U32 kQueriesPerSlot = 6u;
    struct SlotState
    {
        ID3D12Fence* fence = nullptr;
        UINT64 fenceVal = 0u;
        UINT64 freq = 0u;
        bool pending = false;
        bool hasTrace = false;
        bool hasRestir = false;
    };

    ID3D12QueryHeap* queryHeap = nullptr;
    ID3D12Resource* readbackBuf = nullptr;
    bool initFailed = false;
    UINT64 cachedDirectFreq = 0u;
    UINT64 cachedAsyncFreq = 0u;
    SlotState slots[kSlotCount]{};
    std::atomic<std::uint64_t> lastAsMsBits{0u};
    std::atomic<std::uint64_t> lastTraceMsBits{0u};
    std::atomic<std::uint64_t> lastRestirMsBits{0u};

    static std::uint64_t doubleToBits(double v) noexcept
    {
        std::uint64_t b = 0u;
        std::memcpy(&b, &v, sizeof(b));
        return b;
    }

    static double bitsToDouble(std::uint64_t b) noexcept
    {
        double v = 0.0;
        std::memcpy(&v, &b, sizeof(v));
        return v;
    }

    bool hasResources() const noexcept
    {
        return queryHeap != nullptr || readbackBuf != nullptr;
    }

    bool ensureReady(ID3D12Device* dev) noexcept
    {
        if (initFailed || !dev) return false;
        if (queryHeap && readbackBuf) return true;

        D3D12_QUERY_HEAP_DESC qhDesc = {};
        qhDesc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
        qhDesc.Count = kSlotCount * kQueriesPerSlot;
        qhDesc.NodeMask = 0u;
        if (FAILED(dev->CreateQueryHeap(
                &qhDesc, __uuidof(ID3D12QueryHeap), reinterpret_cast<void**>(&queryHeap))) || !queryHeap)
        {
            initFailed = true;
            return false;
        }
        (void)queryHeap->SetName(L"Firedodo_DxrTimestampQueryHeap");

        D3D12_HEAP_PROPERTIES rbHeap = {};
        rbHeap.Type = D3D12_HEAP_TYPE_READBACK;
        rbHeap.CreationNodeMask = 1u;
        rbHeap.VisibleNodeMask = 1u;

        D3D12_RESOURCE_DESC rbDesc = {};
        rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rbDesc.Width = static_cast<UINT64>(kSlotCount * kQueriesPerSlot) * sizeof(UINT64);
        rbDesc.Height = 1u;
        rbDesc.DepthOrArraySize = 1u;
        rbDesc.MipLevels = 1u;
        rbDesc.Format = DXGI_FORMAT_UNKNOWN;
        rbDesc.SampleDesc.Count = 1u;
        rbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        rbDesc.Flags = D3D12_RESOURCE_FLAG_NONE;
        if (FAILED(dev->CreateCommittedResource(
                &rbHeap, D3D12_HEAP_FLAG_NONE, &rbDesc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                __uuidof(ID3D12Resource), reinterpret_cast<void**>(&readbackBuf))) || !readbackBuf)
        {
            queryHeap->Release();
            queryHeap = nullptr;
            initFailed = true;
            return false;
        }
        (void)readbackBuf->SetName(L"Firedodo_DxrTimestampReadback");
        return true;
    }

    void harvestCompleted() noexcept
    {
        if (!readbackBuf) return;
        for (U32 s = 0u; s < kSlotCount; ++s)
        {
            auto& sl = slots[s];
            if (!sl.pending || !sl.fence || sl.fenceVal == 0u || sl.freq == 0u) continue;
            const UINT64 done = sl.fence->GetCompletedValue();
            if (done == UINT64_MAX || done < sl.fenceVal) continue;

            const std::size_t byteOff = static_cast<std::size_t>(s) * kQueriesPerSlot * sizeof(UINT64);
            const D3D12_RANGE rr = {byteOff, byteOff + kQueriesPerSlot * sizeof(UINT64)};
            void* mapped = nullptr;
            if (SUCCEEDED(readbackBuf->Map(0u, &rr, &mapped)) && mapped)
            {
                const auto* ts = reinterpret_cast<const UINT64*>(static_cast<const std::uint8_t*>(mapped) + byteOff);
                const double invFreqMs = 1000.0 / static_cast<double>(sl.freq);
                const double asMs = (ts[1] >= ts[0] && ts[0] > 0u)
                    ? (static_cast<double>(ts[1] - ts[0]) * invFreqMs)
                    : 0.0;
                const double traceMs = (sl.hasTrace && ts[3] >= ts[2] && ts[2] > 0u)
                    ? (static_cast<double>(ts[3] - ts[2]) * invFreqMs)
                    : 0.0;
                const double restirMs = (sl.hasRestir && ts[5] >= ts[4] && ts[4] > 0u)
                    ? (static_cast<double>(ts[5] - ts[4]) * invFreqMs)
                    : 0.0;
                lastAsMsBits.store(doubleToBits(asMs), std::memory_order_relaxed);
                lastTraceMsBits.store(doubleToBits(traceMs), std::memory_order_relaxed);
                lastRestirMsBits.store(doubleToBits(restirMs), std::memory_order_relaxed);
                const D3D12_RANGE ew = {0u, 0u};
                readbackBuf->Unmap(0u, &ew);
            }
            sl.pending = false;
            sl.fence = nullptr;
            sl.fenceVal = 0u;
        }
    }

    bool canRecordSlot(U32 slot) const noexcept
    {
        return queryHeap != nullptr && readbackBuf != nullptr &&
               slot < kSlotCount && !slots[slot].pending;
    }

    void commitSlot(
        U32 slot,
        ID3D12CommandQueue* queue,
        ID3D12Fence* fence,
        UINT64 fenceVal,
        bool isAsync,
        bool hasTrace,
        bool hasRestir) noexcept
    {
        if (slot >= kSlotCount || !queue || !fence || fenceVal == 0u) return;
        UINT64& cachedFreq = isAsync ? cachedAsyncFreq : cachedDirectFreq;
        if (cachedFreq == 0u)
        {
            UINT64 qFreq = 0u;
            if (SUCCEEDED(queue->GetTimestampFrequency(&qFreq)) && qFreq > 0u)
            {
                cachedFreq = qFreq;
            }
        }
        if (cachedFreq == 0u) return;
        slots[slot] = {fence, fenceVal, cachedFreq, true, hasTrace, hasRestir};
    }

    void releaseAssumedDrained() noexcept
    {
        if (readbackBuf)
        {
            readbackBuf->Release();
            readbackBuf = nullptr;
        }
        if (queryHeap)
        {
            queryHeap->Release();
            queryHeap = nullptr;
        }
        for (U32 s = 0u; s < kSlotCount; ++s)
        {
            slots[s] = {};
        }
        cachedDirectFreq = 0u;
        cachedAsyncFreq = 0u;
        initFailed = false;
        lastAsMsBits.store(0u, std::memory_order_relaxed);
        lastTraceMsBits.store(0u, std::memory_order_relaxed);
        lastRestirMsBits.store(0u, std::memory_order_relaxed);
    }
};

static DxrGpuTimestampRing sDxrGpuTimestampRing{};

// Wildfire R154 (Path Tracing Steg 2): Spatiotemporal ReSTIR DI reservoir & radiance textures.
// All resources rest in D3D12_RESOURCE_STATE_COMMON between frames so both Direct and Async Compute
// queues can transition them cleanly, and diDenoisedTex is allocated lazily only when DLSS-RR is off.
struct DxrRestirDiResources
{
    ID3D12Resource* resHistoryTex = nullptr; // R32G32B32A32_UINT (16 B/px)
    ID3D12Resource* resTempTex    = nullptr; // R32G32B32A32_UINT (16 B/px)
    ID3D12Resource* diRawOutTex   = nullptr; // R16G16B16A16_FLOAT (8 B/px)
    ID3D12Resource* diDenoisedTex = nullptr; // R16G16B16A16_FLOAT (8 B/px, non-RR only)
    U32 width = 0u;
    U32 height = 0u;
    bool historyValid = false;
    float lastCamPos[3] = {0.0f, 0.0f, 0.0f};
    bool hasLastCamPos = false;

    bool hasResources() const noexcept
    {
        return resHistoryTex != nullptr || resTempTex != nullptr ||
               diRawOutTex != nullptr || diDenoisedTex != nullptr;
    }

    std::uint64_t vramBytes() const noexcept
    {
        const std::uint64_t px = static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height);
        if (px == 0u) return 0u;
        std::uint64_t total = 0u;
        if (resHistoryTex) total += px * 16ull;
        if (resTempTex)    total += px * 16ull;
        if (diRawOutTex)   total += px * 8ull;
        if (diDenoisedTex) total += px * 8ull;
        return total;
    }

    bool retireFenceSafe(
        void* devPtr, void* qPtr,
        void* fencePtr, void* fenceEventPtr, UINT64& fenceVal,
        void* presFencePtr, void* presFenceEventPtr, UINT64& presFenceVal,
        UINT64 presCount) noexcept
    {
        bool ok = true;
        const std::uint64_t px = static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height);
        if (resHistoryTex && !retireD3D12ResourceFenceDeferredOrDrain(
                resHistoryTex, px * 16ull,
                devPtr, qPtr, fencePtr, fenceEventPtr, fenceVal,
                presFencePtr, presFenceEventPtr, presFenceVal, presCount, "dxr-restir-hist-retire"))
        {
            ok = false;
        }
        if (resTempTex && !retireD3D12ResourceFenceDeferredOrDrain(
                resTempTex, px * 16ull,
                devPtr, qPtr, fencePtr, fenceEventPtr, fenceVal,
                presFencePtr, presFenceEventPtr, presFenceVal, presCount, "dxr-restir-temp-retire"))
        {
            ok = false;
        }
        if (diRawOutTex && !retireD3D12ResourceFenceDeferredOrDrain(
                diRawOutTex, px * 8ull,
                devPtr, qPtr, fencePtr, fenceEventPtr, fenceVal,
                presFencePtr, presFenceEventPtr, presFenceVal, presCount, "dxr-restir-out-retire"))
        {
            ok = false;
        }
        if (diDenoisedTex && !retireD3D12ResourceFenceDeferredOrDrain(
                diDenoisedTex, px * 8ull,
                devPtr, qPtr, fencePtr, fenceEventPtr, fenceVal,
                presFencePtr, presFenceEventPtr, presFenceVal, presCount, "dxr-restir-denoise-retire"))
        {
            ok = false;
        }
        if (ok)
        {
            width = 0u;
            height = 0u;
        }
        historyValid = false;
        hasLastCamPos = false;
        return ok;
    }

    void releaseAssumedDrained() noexcept
    {
        if (resHistoryTex) { resHistoryTex->Release(); resHistoryTex = nullptr; }
        if (resTempTex)    { resTempTex->Release();    resTempTex = nullptr; }
        if (diRawOutTex)   { diRawOutTex->Release();   diRawOutTex = nullptr; }
        if (diDenoisedTex) { diDenoisedTex->Release(); diDenoisedTex = nullptr; }
        width = 0u;
        height = 0u;
        historyValid = false;
        hasLastCamPos = false;
    }

    bool ensureReady(
        ID3D12Device* dev,
        U32 w,
        U32 h,
        bool needDenoise,
        void* devPtr, void* qPtr,
        void* fencePtr, void* fenceEventPtr, UINT64& fenceVal,
        void* presFencePtr, void* presFenceEventPtr, UINT64& presFenceVal,
        UINT64 presCount) noexcept
    {
        if (!dev || w < 64u || h < 64u) return false;
        if ((width != w || height != h) && hasResources())
        {
            if (!retireFenceSafe(
                    devPtr, qPtr, fencePtr, fenceEventPtr, fenceVal,
                    presFencePtr, presFenceEventPtr, presFenceVal, presCount))
            {
                return false;
            }
        }
        if (!needDenoise && diDenoisedTex)
        {
            const std::uint64_t px = static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height);
            (void)retireD3D12ResourceFenceDeferredOrDrain(
                diDenoisedTex, px * 8ull,
                devPtr, qPtr, fencePtr, fenceEventPtr, fenceVal,
                presFencePtr, presFenceEventPtr, presFenceVal, presCount, "dxr-restir-denoise-trim");
        }

        auto createTex2d = [&](ID3D12Resource*& dst, DXGI_FORMAT fmt, const wchar_t* debugName) noexcept -> bool
        {
            if (dst) return true;
            D3D12_HEAP_PROPERTIES hp = {};
            hp.Type = D3D12_HEAP_TYPE_DEFAULT;
            hp.CreationNodeMask = 1u;
            hp.VisibleNodeMask = 1u;

            D3D12_RESOURCE_DESC rd = {};
            rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            rd.Width = w;
            rd.Height = h;
            rd.DepthOrArraySize = 1u;
            rd.MipLevels = 1u;
            rd.Format = fmt;
            rd.SampleDesc.Count = 1u;
            rd.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
            rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            if (FAILED(dev->CreateCommittedResource(
                    &hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COMMON, nullptr,
                    __uuidof(ID3D12Resource), reinterpret_cast<void**>(&dst))) || !dst)
            {
                dst = nullptr;
                return false;
            }
            (void)dst->SetName(debugName);
            return true;
        };

        const bool wasAllocated = (resHistoryTex != nullptr && resTempTex != nullptr && diRawOutTex != nullptr &&
                                   width == w && height == h);
        if (!createTex2d(resHistoryTex, DXGI_FORMAT_R32G32B32A32_UINT, L"Firedodo_DxrRestirDiHistory") ||
            !createTex2d(resTempTex, DXGI_FORMAT_R32G32B32A32_UINT, L"Firedodo_DxrRestirDiTemp") ||
            !createTex2d(diRawOutTex, DXGI_FORMAT_R16G16B16A16_FLOAT, L"Firedodo_DxrRestirDiOut"))
        {
            return false;
        }
        if (needDenoise)
        {
            if (!createTex2d(diDenoisedTex, DXGI_FORMAT_R16G16B16A16_FLOAT, L"Firedodo_DxrRestirDiDenoised"))
            {
                // Fall back cleanly to raw ReSTIR output rather than failing the whole pass.
                diDenoisedTex = nullptr;
            }
        }
        width = w;
        height = h;
        if (!wasAllocated)
        {
            historyValid = false;
            hasLastCamPos = false;
        }
        return true;
    }
};

static DxrRestirDiResources sDxrRestirDiResources{};
static std::atomic<ID3D12Resource*> sLastDxrRestirDiRes{nullptr};
static std::atomic<ID3D12Resource*> sLastDxrDiffuseGiRes{nullptr};

// Wildfire R155 (Path Tracing Steg 4): World-Space Multi-Resolution Spatial Hash Radiance Cache.
// Fixed 524,288-cell table (3 x 8 MB = 24 MB VRAM), resting in D3D12_RESOURCE_STATE_COMMON
// between frames for clean Direct & Async Compute transitions.
struct DxrRadCacheResources
{
    static constexpr U32 kCapacity = 524288u; // 2^19 cells (power-of-two mask)
    static constexpr UINT64 kBufBytes = static_cast<UINT64>(kCapacity) * 16ull; // 8 MB each

    ID3D12Resource* keysBuf     = nullptr; // RWStructuredBuffer<uint4>
    ID3D12Resource* accumBuf    = nullptr; // RWStructuredBuffer<uint4>
    ID3D12Resource* resolvedBuf = nullptr; // StructuredBuffer/RWStructuredBuffer<float4>
    bool historyValid = false;
    float lastCamPos[3] = {0.0f, 0.0f, 0.0f};
    bool hasLastCamPos = false;
    U32 frameCounter = 0u;

    bool hasResources() const noexcept
    {
        return keysBuf != nullptr || accumBuf != nullptr || resolvedBuf != nullptr;
    }

    std::uint64_t vramBytes() const noexcept
    {
        std::uint64_t total = 0u;
        if (keysBuf)     total += kBufBytes;
        if (accumBuf)    total += kBufBytes;
        if (resolvedBuf) total += kBufBytes;
        return total;
    }

    bool retireFenceSafe(
        void* devPtr, void* qPtr,
        void* fencePtr, void* fenceEventPtr, UINT64& fenceVal,
        void* presFencePtr, void* presFenceEventPtr, UINT64& presFenceVal,
        UINT64 presCount) noexcept
    {
        bool ok = true;
        if (keysBuf && !retireD3D12ResourceFenceDeferredOrDrain(
                keysBuf, kBufBytes,
                devPtr, qPtr, fencePtr, fenceEventPtr, fenceVal,
                presFencePtr, presFenceEventPtr, presFenceVal, presCount, "dxr-radcache-keys-retire"))
        {
            ok = false;
        }
        if (accumBuf && !retireD3D12ResourceFenceDeferredOrDrain(
                accumBuf, kBufBytes,
                devPtr, qPtr, fencePtr, fenceEventPtr, fenceVal,
                presFencePtr, presFenceEventPtr, presFenceVal, presCount, "dxr-radcache-accum-retire"))
        {
            ok = false;
        }
        if (resolvedBuf && !retireD3D12ResourceFenceDeferredOrDrain(
                resolvedBuf, kBufBytes,
                devPtr, qPtr, fencePtr, fenceEventPtr, fenceVal,
                presFencePtr, presFenceEventPtr, presFenceVal, presCount, "dxr-radcache-resolved-retire"))
        {
            ok = false;
        }
        historyValid = false;
        hasLastCamPos = false;
        return ok;
    }

    void releaseAssumedDrained() noexcept
    {
        auto rel = [](ID3D12Resource*& r) noexcept {
            if (r) { r->Release(); r = nullptr; }
        };
        rel(keysBuf);
        rel(accumBuf);
        rel(resolvedBuf);
        historyValid = false;
        hasLastCamPos = false;
    }

    bool ensureReady(ID3D12Device* dev) noexcept
    {
        if (!dev)
        {
            return false;
        }
        if (keysBuf && accumBuf && resolvedBuf)
        {
            return true;
        }
        D3D12_HEAP_PROPERTIES hp = {};
        hp.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC bd = {};
        bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        bd.Width = kBufBytes;
        bd.Height = 1u;
        bd.DepthOrArraySize = 1u;
        bd.MipLevels = 1u;
        bd.Format = DXGI_FORMAT_UNKNOWN;
        bd.SampleDesc.Count = 1u;
        bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        bd.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

        auto createBuf = [&](ID3D12Resource*& outRes, const wchar_t* name) noexcept -> bool {
            if (outRes) return true;
            if (FAILED(dev->CreateCommittedResource(
                    &hp, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_COMMON,
                    nullptr, __uuidof(ID3D12Resource), reinterpret_cast<void**>(&outRes))) || !outRes)
            {
                return false;
            }
            (void)outRes->SetName(name);
            return true;
        };
        if (!createBuf(keysBuf, L"Firedodo_DxrRadCacheKeys") ||
            !createBuf(accumBuf, L"Firedodo_DxrRadCacheAccum") ||
            !createBuf(resolvedBuf, L"Firedodo_DxrRadCacheResolved"))
        {
            return false;
        }
        historyValid = false;
        return true;
    }
};

static DxrRadCacheResources sDxrRadCacheResources{};

static void publishDxrBridgeTlasAndRtVramBytes(
    UINT64 tlasBytes,
    UINT64 blasBytes,
    void* reflRes,
    void* shadowRes,
    U32 rtW,
    U32 rtH) noexcept
{
    std::uint64_t total = tlasBytes + blasBytes;
    const std::uint64_t px = static_cast<std::uint64_t>(rtW) * static_cast<std::uint64_t>(rtH);
    if (reflRes && px > 0u) total += px * 8ull;   // R16G16B16A16_FLOAT
    if (shadowRes && px > 0u) total += px * 4ull; // R8G8B8A8_UNORM
    total += sDxrRestirDiResources.vramBytes();
    total += sDxrRadCacheResources.vramBytes();
    sDxrBridgeTlasAndRtVramBytes.store(total, std::memory_order_relaxed);
}
}

// ============================================================================
// <FS:Firedodo> DirectX Raytracing (DXR) via RTX RT Cores
// ============================================================================

bool FiredodoRenderBridge::isDXREnabled() const
{
    if (!mDXRSupported) return false;
    if (tActiveBridgeRenderPacket != nullptr)
    {
        return tActiveBridgeRenderPacket->settings.renderDirectXRaytracing;
    }
    static LLCachedControl<bool> sDXREnabled(gSavedSettings, "RenderDirectXRaytracing", false);
    return sDXREnabled();
}

void FiredodoRenderBridge::setDXREnabled(bool enabled)
{
    if (gSavedSettings.controlExists("RenderDirectXRaytracing"))
    {
        gSavedSettings.setBOOL("RenderDirectXRaytracing", enabled);
    }
    if (!enabled)
    {
        mDXRActive = false;
    }
}

bool FiredodoRenderBridge::initDXR()
{
    // R94 (DXR Sec 5): Legacy startup entrypoint is unused; live DXR initialization runs lazily
    // inside executeRayTracing() once real scene BLAS geometry is present. Public header ABI retained.
    mDXRActive = false;
    return false;
}

void FiredodoRenderBridge::shutdownDXR()
{
    sLastDxrRestirDiRes.store(nullptr, std::memory_order_release);
    sLastDxrDiffuseGiRes.store(nullptr, std::memory_order_release);
    sDxrBridgeTlasAndRtVramBytes.store(0u, std::memory_order_relaxed);
    sDxrSessionInitFailed.store(false, std::memory_order_release);
    firedodoFlushRenderThread();
    ScopedForceBridgeSyncDrain forceSyncDrain;
    (void)firedodoFinishPendingAsyncDxrComputeOnDirectQueue();
    sAsyncDxrCompute.drainAndRelease(true);
    releaseRTResources();

    if (mInstanceDescBuffer || mScratchBuffer || mMeshVertexBuffer || mMeshIndexBuffer ||
        mBLASBuffer || mTLASBuffer ||
        sDynamicSkinnedBLASBuffer || sDynamicSkinnedScratchBuffer ||
        !sDynamicSkinnedSliceBlasCache.empty() ||
        sSkinnedBlasSlabPool.hasAnyResources() ||
        sStaticArenaBLASBuffer || sStaticArenaScratchBuffer ||
        !sMultiPartStaticBlasCache.empty() ||
        sStaticBlasSlabPool.hasAnyResources() ||
        sStaticOmmSlabPool.hasAnyResources() ||
        sDxrCompactionRing.hasAnyResources() ||
        sDxrOmmBakeStagingRaw[0] || sDxrOmmBakeStagingRaw[1] || sDxrOmmBakeStagingRaw[2] ||
        sDxrOmmBakeStagingDescs[0] || sDxrOmmBakeStagingDescs[1] || sDxrOmmBakeStagingDescs[2] ||
        sDxrMultiPartMetaUpload[0] || sDxrMultiPartExtrasUpload[0] ||
        sDxrMultiPartMetaUpload[1] || sDxrMultiPartExtrasUpload[1] ||
        sDxrMultiPartMetaUpload[2] || sDxrMultiPartExtrasUpload[2] ||
        sDxrBindlessCbUpload || sDxrFallbackMetaUpload ||
        sDxrBindlessCsPso || sDxrRestirTemporalPso || sDxrRestirSpatialShadePso || sDxrRestirDenoisePso ||
        sDxrRadCacheResolvePso || sDxrBindlessRootSig ||
        sDxrSerRtPso || sDxrSerSbtUpload ||
        sDxrOmmBakePso || sDxrOmmBakeRootSig ||
        sDxrGpuTimestampRing.hasResources() ||
        sDxrRestirDiResources.hasResources() ||
        sDxrRadCacheResources.hasResources())
    {
        if (!waitBridgeD3D12QueueForRelease(
                mD3D12Device, mD3D12Queue,
                mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                mD3D12PresentCount, "dxr-bvh-release"))
        {
            mDXRActive = false;
            return;
        }
        flushBridgeDeferredReleasesAssumedDrained();
    }

    releaseDynamicSkinnedBLASResourcesAssumedDrained();
    releaseDxrBindlessResourcesAssumedDrained(true);
    sDxrGpuTimestampRing.releaseAssumedDrained();
    sDxrRestirDiResources.releaseAssumedDrained();
    sDxrRadCacheResources.releaseAssumedDrained();

    if (mInstanceDescBuffer)
    {
        auto* instRes = reinterpret_cast<ID3D12Resource*>(mInstanceDescBuffer);
        unmapDxrUploadPointer(instRes, sDxrInstanceDescMapped);
        instRes->Release();
        mInstanceDescBuffer = nullptr;
    }
    if (mScratchBuffer)
    {
        reinterpret_cast<ID3D12Resource*>(mScratchBuffer)->Release();
        mScratchBuffer = nullptr;
    }
    if (mMeshVertexBuffer)
    {
        reinterpret_cast<ID3D12Resource*>(mMeshVertexBuffer)->Release();
        mMeshVertexBuffer = nullptr;
    }
    if (mMeshIndexBuffer)
    {
        reinterpret_cast<ID3D12Resource*>(mMeshIndexBuffer)->Release();
        mMeshIndexBuffer = nullptr;
    }
    if (mBLASBuffer)
    {
        reinterpret_cast<ID3D12Resource*>(mBLASBuffer)->Release();
        mBLASBuffer = nullptr;
    }
    if (mTLASBuffer)
    {
        reinterpret_cast<ID3D12Resource*>(mTLASBuffer)->Release();
        mTLASBuffer = nullptr;
    }

    mTLASSize = 0;
    mBLASSize = 0;
    mInstanceCount = 0;
    sDxrTlasScratchCapBytes = 0u;
    mDXRActive = false;
    sNativeRtxBudgetSuppressedFlag.store(false, std::memory_order_relaxed);
    sNativePtVramSoftPressureFlag.store(false, std::memory_order_relaxed);
    resetNativeRtxBudgetHysteresis();
    for (int i = 0; i < kD3D12AuxAllocatorRingSize; ++i)
    {
        sDxrAuxAllocatorBloated[i] = false;
    }
    LL_INFOS("Firedodo") << "DirectX Raytracing (DXR) subsystem shutdown complete." << LL_ENDL;
}

bool FiredodoRenderBridge::allocateRTResources(U32 w, U32 h)
{
    if (mRTTexWidth == w && mRTTexHeight == h &&
        mRTReflectionSharedD3D12 && mRTShadowSharedD3D12 && mRTDiffuseGiSharedD3D12)
    {
        return true;
    }

    if (!mRTReflectionGL && !mRTReflectionGLHandle &&
        !mRTShadowGL && !mRTShadowGLHandle)
    {
        const std::uint64_t oldReflBytes =
            static_cast<std::uint64_t>(mRTTexWidth) *
            static_cast<std::uint64_t>(mRTTexHeight) * 8ULL;
        const std::uint64_t oldShadowBytes =
            static_cast<std::uint64_t>(mRTTexWidth) *
            static_cast<std::uint64_t>(mRTTexHeight) * 4ULL;
        firedodoInvalidatePrevFrameDxrShadowMaskResource();
        sLastDxrDiffuseGiRes.store(nullptr, std::memory_order_release);
        if (!retireVoidD3D12ResourceFenceDeferredOrDrain(
                mRTReflectionSharedD3D12, oldReflBytes,
                mD3D12Device, mD3D12Queue,
                mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                mD3D12PresentCount, "dxr-rt-refl-resize") ||
            !retireVoidD3D12ResourceFenceDeferredOrDrain(
                mRTShadowSharedD3D12, oldShadowBytes,
                mD3D12Device, mD3D12Queue,
                mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                mD3D12PresentCount, "dxr-rt-shadow-resize") ||
            !retireVoidD3D12ResourceFenceDeferredOrDrain(
                mRTDiffuseGiSharedD3D12, oldReflBytes,
                mD3D12Device, mD3D12Queue,
                mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                mD3D12PresentCount, "dxr-rt-diffgi-resize"))
        {
            return false;
        }
        mRTTexWidth = 0;
        mRTTexHeight = 0;
    }
    else
    {
        releaseRTResources();
        if (mRTReflectionSharedD3D12 || mRTShadowSharedD3D12 || mRTDiffuseGiSharedD3D12)
        {
            return false;
        }
    }

    ID3D12Device* dev12 = reinterpret_cast<ID3D12Device*>(mD3D12Device);
    if (!dev12)
    {
        return false;
    }

    mRTReflectionSharedD3D12 = MakeD3D12Tex(dev12, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, true);
    mRTShadowSharedD3D12 = MakeD3D12Tex(dev12, w, h, DXGI_FORMAT_R8G8B8A8_UNORM, true);
    mRTDiffuseGiSharedD3D12 = MakeD3D12Tex(dev12, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, true);
    mRTReflectionGL = nullptr;
    mRTReflectionGLHandle = nullptr;
    mRTShadowGL = nullptr;
    mRTShadowGLHandle = nullptr;
    if (!mRTReflectionSharedD3D12 || !mRTShadowSharedD3D12 || !mRTDiffuseGiSharedD3D12)
    {
        if (mRTReflectionSharedD3D12)
        {
            reinterpret_cast<ID3D12Resource*>(mRTReflectionSharedD3D12)->Release();
            mRTReflectionSharedD3D12 = nullptr;
        }
        if (mRTShadowSharedD3D12)
        {
            reinterpret_cast<ID3D12Resource*>(mRTShadowSharedD3D12)->Release();
            mRTShadowSharedD3D12 = nullptr;
        }
        if (mRTDiffuseGiSharedD3D12)
        {
            reinterpret_cast<ID3D12Resource*>(mRTDiffuseGiSharedD3D12)->Release();
            mRTDiffuseGiSharedD3D12 = nullptr;
        }
        return false;
    }
    mRTTexWidth = w;
    mRTTexHeight = h;
    publishDxrBridgeTlasAndRtVramBytes(
        mTLASSize, mBLASSize, mRTReflectionSharedD3D12, mRTShadowSharedD3D12, mRTTexWidth, mRTTexHeight);
    LL_INFOS("Firedodo") << "DXR RT Resources allocated: " << w << "x" << h
                         << " (Native D3D12 DEFAULT UAV)" << LL_ENDL;
    return true;
}

static S32 sDXRInstanceSliceSlot = 0;
static std::array<U64, 3> sDXRInstanceSliceFences{};

namespace
{
struct PendingAsyncDxrComputeSync
{
    bool active = false;
    ID3D12CommandQueue* directQueue = nullptr;
    ID3D12GraphicsCommandList4* directCmdList4 = nullptr;
    ID3D12CommandAllocator* alloc = nullptr;
    void* deviceVoid = nullptr;
    void* queueVoid = nullptr;
    void* fenceVoid = nullptr;
    void* fenceEventVoid = nullptr;
    U64* fenceValuePtr = nullptr;
    void* presentFenceVoid = nullptr;
    void* presentFenceEventVoid = nullptr;
    U64* presentFenceValuePtr = nullptr;
    U64* presentCountPtr = nullptr;
    bool dxrUsedAuxAlloc = false;
    S32 dxrAllocSlotIdx = 0;
    UINT64 dxrSigVal = 0u;
    UINT dxrSlot = 0u;
    D3D12_RESOURCE_BARRIER directPreBarriers[4] = {};
    UINT directPreCount = 0u;
    bool directPreSubmitted = false;
    bool useStaticArenaBlas = false;
    bool isMultiPartStatic = false;
    bool useSkinnedMultiPartBlas = false;
    firedodo_dxr_static::GeometryKey staticCandidate{};
    std::vector<std::size_t> activeStaticCacheIndices;
    std::vector<std::size_t> skinnedCacheIndices;
    std::vector<DxrBlasAllocation> pendingCompactionOldAllocs;
    U64* outReflectionSubmission = nullptr;
    bool* outDxrActive = nullptr;
};

static bool sAllowDeferredAsyncDxrWait = false;
static PendingAsyncDxrComputeSync sPendingAsyncDxrComputeSync{};
} // namespace

bool firedodoHasDirectNativeDxrInitFailed() noexcept
{
    return sDxrSessionInitFailed.load(std::memory_order_acquire);
}

void firedodoRetireIdleDxrTlasScratchAndInstFenceSafe(
    void*& tlasBuffer,
    UINT64& tlasSize,
    void*& scratchBuffer,
    void*& instBuffer,
    UINT& instCount,
    void* devicePtr,
    void* queuePtr,
    void* fencePtr,
    void* fenceEventPtr,
    UINT64& fenceValue,
    void* presentFencePtr,
    void* presentFenceEventPtr,
    UINT64& presentFenceValue,
    UINT64 presentCount) noexcept
{
    if (tlasBuffer)
    {
        const UINT64 oldBytes = tlasSize;
        if (retireVoidD3D12ResourceFenceDeferredOrDrain(
                tlasBuffer, oldBytes,
                devicePtr, queuePtr,
                fencePtr, fenceEventPtr, fenceValue,
                presentFencePtr, presentFenceEventPtr, presentFenceValue,
                presentCount, "dxr-idle-tlas-retire"))
        {
            tlasSize = 0u;
            sDxrBridgeTlasAndRtVramBytes.store(0u, std::memory_order_relaxed);
            sLastBuiltTLASBuffer = nullptr;
            sLastBuiltTLASInstanceCount = 0u;
            sConsecutiveTlasUpdates = 0u;
            sHasLastTlasBuildCamPos = false;
        }
    }
    if (scratchBuffer)
    {
        const UINT64 oldBytes = sDxrTlasScratchCapBytes;
        if (retireVoidD3D12ResourceFenceDeferredOrDrain(
                scratchBuffer, oldBytes,
                devicePtr, queuePtr,
                fencePtr, fenceEventPtr, fenceValue,
                presentFencePtr, presentFenceEventPtr, presentFenceValue,
                presentCount, "dxr-idle-scratch-retire"))
        {
            sDxrTlasScratchCapBytes = 0u;
        }
    }
    if (instBuffer)
    {
        auto* instRes = reinterpret_cast<ID3D12Resource*>(instBuffer);
        const UINT64 oldBytes = instRes ? instRes->GetDesc().Width : 0u;
        unmapDxrUploadPointer(instRes, sDxrInstanceDescMapped);
        if (retireVoidD3D12ResourceFenceDeferredOrDrain(
                instBuffer, oldBytes,
                devicePtr, queuePtr,
                fencePtr, fenceEventPtr, fenceValue,
                presentFencePtr, presentFenceEventPtr, presentFenceValue,
                presentCount, "dxr-idle-inst-retire"))
        {
            instCount = 0u;
            sDXRInstanceSliceSlot = 0;
            sDXRInstanceSliceFences = {};
        }
    }
}

void firedodoSetAsyncDxrDeferWaitForDirectOverlap(bool defer) noexcept
{
    sAllowDeferredAsyncDxrWait = defer;
}

bool firedodoHasPendingAsyncDxrCompute() noexcept
{
    return sPendingAsyncDxrComputeSync.active;
}

void firedodoDiscardPendingAsyncDxrComputeOnDeviceLost() noexcept
{
    if (!sPendingAsyncDxrComputeSync.active)
    {
        return;
    }
    for (auto& oldAlloc : sPendingAsyncDxrComputeSync.pendingCompactionOldAllocs)
    {
        if (oldAlloc.dedicatedRes != nullptr)
        {
            const UINT64 cap = oldAlloc.byteSize;
            oldAlloc.dedicatedRes->Release();
            oldAlloc.dedicatedRes = nullptr;
            if (sStaticBlasSlabPool.totalDedicatedBytes >= cap)
            {
                sStaticBlasSlabPool.totalDedicatedBytes -= cap;
            }
            else
            {
                sStaticBlasSlabPool.totalDedicatedBytes = 0u;
            }
        }
        oldAlloc = {};
    }
    sPendingAsyncDxrComputeSync.pendingCompactionOldAllocs.clear();
    sPendingAsyncDxrComputeSync.activeStaticCacheIndices.clear();
    sPendingAsyncDxrComputeSync.skinnedCacheIndices.clear();
    sPendingAsyncDxrComputeSync.active = false;
    sPendingAsyncDxrComputeSync = {};
}

std::uint32_t firedodoQueryLastDxrBlasCompactedCount() noexcept
{
    return sDxrLastCompactedCount;
}

bool firedodoFinishPendingAsyncDxrComputeOnDirectQueue() noexcept
{
    if (!sPendingAsyncDxrComputeSync.active)
    {
        return true;
    }

    PendingAsyncDxrComputeSync pending = std::move(sPendingAsyncDxrComputeSync);
    sPendingAsyncDxrComputeSync = {};
    pending.active = false;

    ID3D12CommandQueue* const directQueue = pending.directQueue;
    ID3D12GraphicsCommandList4* const directCmdList4 = pending.directCmdList4;
    ID3D12CommandAllocator* const alloc = pending.alloc;
    const UINT64 dxrSigVal = pending.dxrSigVal;
    D3D12_RESOURCE_BARRIER directPreBarriers[4] = {};
    const UINT directPreCount = std::min<UINT>(pending.directPreCount, 4u);
    for (UINT bi = 0u; bi < directPreCount; ++bi)
    {
        directPreBarriers[bi] = pending.directPreBarriers[bi];
    }

    const bool directWaited = (directQueue != nullptr && sAsyncDxrCompute.fence != nullptr) &&
        SUCCEEDED(directQueue->Wait(sAsyncDxrCompute.fence, dxrSigVal));

    if (pending.directPreSubmitted && directCmdList4 != nullptr && alloc != nullptr && directQueue != nullptr)
    {
        if (SUCCEEDED(directCmdList4->Reset(alloc, nullptr)))
        {
            emitReverseTransitionBarriers(directCmdList4, directPreBarriers, directPreCount);
            if (SUCCEEDED(directCmdList4->Close()))
            {
                ID3D12CommandList* postLists[] = { directCmdList4 };
                directQueue->ExecuteCommandLists(1u, postLists);
            }
        }
    }

    const bool bridgeSignaled = (pending.fenceValuePtr != nullptr) &&
        recordRtxPresentFrameCommandAllocatorFence(
            pending.dxrUsedAuxAlloc,
            pending.dxrAllocSlotIdx,
            pending.queueVoid,
            pending.fenceVoid,
            *pending.fenceValuePtr);
    const bool reflectionFenced = bridgeSignaled && directWaited;
    const U64 finalFence = pending.fenceValuePtr ? *pending.fenceValuePtr : 0u;

    if (pending.dxrSlot < 3u)
    {
        sDXRInstanceSliceFences[pending.dxrSlot] = finalFence;
    }
    if (pending.dxrSlot < DxrBlasCompactionRing::kSlotCount)
    {
        sDxrCompactionRing.slots[pending.dxrSlot].bridgeFence = finalFence;
    }

    if (pending.isMultiPartStatic && pending.useStaticArenaBlas)
    {
        for (std::size_t idx : pending.activeStaticCacheIndices)
        {
            if (idx < sMultiPartStaticBlasCache.size())
            {
                sMultiPartStaticBlasCache[idx].lastSubmittedFence = finalFence;
                if (reflectionFenced)
                {
                    sMultiPartStaticBlasCache[idx].built = true;
                    if (sMultiPartStaticBlasCache[idx].hasOmm)
                    {
                        sMultiPartStaticBlasCache[idx].ommBuilt = true;
                    }
                }
            }
        }
        if (reflectionFenced &&
            sCachedMultiPartStaticSnap.snapshotEpoch != 0u &&
            sCachedMultiPartStaticSnap.cacheIndices.size() == pending.activeStaticCacheIndices.size())
        {
            sCachedMultiPartStaticSnap.allBuiltConfirmed = true;
            sCachedMultiPartStaticSnap.blasCacheMutationEpoch = sMultiPartBlasCacheMutationEpoch;
        }
    }
    else if (pending.useStaticArenaBlas)
    {
        sStaticArenaBlasHistory.noteExecuted(pending.staticCandidate, finalFence, reflectionFenced);
    }

    if (pending.useSkinnedMultiPartBlas)
    {
        for (std::size_t idx : pending.skinnedCacheIndices)
        {
            if (idx < sDynamicSkinnedSliceBlasCache.size())
            {
                auto& entry = sDynamicSkinnedSliceBlasCache[idx];
                entry.lastSubmittedFence = finalFence;
                entry.built = reflectionFenced;
                if (reflectionFenced && entry.pendingPoseHash != 0u)
                {
                    entry.poseHash = entry.pendingPoseHash;
                }
            }
        }
    }

    ID3D12Fence* const bridgeFenceObj = reinterpret_cast<ID3D12Fence*>(pending.fenceVoid);
    const std::uint64_t nowCompletedBridgeFence =
        bridgeFenceObj ? static_cast<std::uint64_t>(bridgeFenceObj->GetCompletedValue()) : 0u;
    if (pending.fenceValuePtr && pending.presentFenceValuePtr && pending.presentCountPtr)
    {
        for (auto& oldAlloc : pending.pendingCompactionOldAllocs)
        {
            (void)sStaticBlasSlabPool.freeAllocation(
                oldAlloc,
                finalFence,
                true,
                nowCompletedBridgeFence,
                pending.deviceVoid,
                pending.queueVoid,
                pending.fenceVoid,
                pending.fenceEventVoid,
                *pending.fenceValuePtr,
                pending.presentFenceVoid,
                pending.presentFenceEventVoid,
                *pending.presentFenceValuePtr,
                *pending.presentCountPtr,
                "dxr-blas-compact-retire",
                dxrSigVal);
        }
    }

    if (reflectionFenced)
    {
        publishClosedRtxPresentFrameCommandAllocator(alloc, pending.dxrUsedAuxAlloc, pending.dxrAllocSlotIdx);
    }
    else
    {
        sLastBuiltMultiPartBlasAddrs.clear();
        sLastBuiltStaticSnapEpoch = 0u;
        sLastBuiltStaticBlasMutationEpoch = 0u;
        sLastBuiltStaticSnapPartCount = 0u;
        sLastBuiltSkinnedBlasAddrs.clear();
        sLastBuiltTLASBuffer = nullptr;
        sLastBuiltTLASInstanceCount = 0u;
        sConsecutiveTlasUpdates = 0u;
        sHasLastTlasBuildCamPos = false;
        sLastBuiltTLASSlot0BLASAddress = 0u;
        sLastBuiltTLASSlot3BLASAddress = 0u;
        sLastBuiltTLASSkinnedTriVerts = 0u;
        if (pending.outReflectionSubmission)
        {
            *pending.outReflectionSubmission = 0u;
        }
        if (pending.outDxrActive)
        {
            *pending.outDxrActive = false;
        }
        sLastDxrRestirDiRes.store(nullptr, std::memory_order_release);
        sLastDxrDiffuseGiRes.store(nullptr, std::memory_order_release);
        sDxrRestirDiResources.historyValid = false;
        sDxrRadCacheResources.historyValid = false;
    }

    return reflectionFenced;
}

void FiredodoRenderBridge::releaseRTResources()
{
    sLastDxrRestirDiRes.store(nullptr, std::memory_order_release);
    sLastDxrDiffuseGiRes.store(nullptr, std::memory_order_release);
    extern void firedodoInvalidatePrevFrameDxrShadowMaskResource() noexcept;
    firedodoInvalidatePrevFrameDxrShadowMaskResource();
    (void)firedodoFinishPendingAsyncDxrComputeOnDirectQueue();
    mNativeRrReflectionSubmission = 0u;
    if (!sForceBridgeSyncDrain && !mRTReflectionGL && !mRTShadowGL && mD3D12Fence != nullptr)
    {
        retireAllDxrAccelerationCachesFenceSafe(
            mD3D12Device, mD3D12Queue,
            mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
            mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
            mD3D12PresentCount);

        bool allRetired = true;
        for (UINT slice = 0u; slice < 3u; ++slice)
        {
            if (sDxrMultiPartMetaUpload[slice])
            {
                unmapDxrUploadPointer(sDxrMultiPartMetaUpload[slice], sDxrMultiPartMetaMapped[slice]);
                if (!retireD3D12ResourceFenceDeferredOrDrain(
                        sDxrMultiPartMetaUpload[slice], 0u,
                        mD3D12Device, mD3D12Queue,
                        mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                        mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                        mD3D12PresentCount, "dxr-rt-meta-upload-retire"))
                {
                    allRetired = false;
                }
                else
                {
                    sDxrMultiPartMetaCap[slice] = 0u;
                }
            }
            if (sDxrMultiPartExtrasUpload[slice])
            {
                unmapDxrUploadPointer(sDxrMultiPartExtrasUpload[slice], sDxrMultiPartExtrasMapped[slice]);
                if (!retireD3D12ResourceFenceDeferredOrDrain(
                        sDxrMultiPartExtrasUpload[slice], 0u,
                        mD3D12Device, mD3D12Queue,
                        mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                        mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                        mD3D12PresentCount, "dxr-rt-extras-upload-retire"))
                {
                    allRetired = false;
                }
                else
                {
                    sDxrMultiPartExtrasCap[slice] = 0u;
                }
            }
        }
        invalidateDxrPerSliceUploadCaches();
        unmapDxrUploadPointer(sDxrBindlessCbUpload, sDxrBindlessCbMapped);
        if (sDxrBindlessCbUpload &&
            !retireD3D12ResourceFenceDeferredOrDrain(
                sDxrBindlessCbUpload, 0u,
                mD3D12Device, mD3D12Queue,
                mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                mD3D12PresentCount, "dxr-rt-cb-upload-retire"))
        {
            allRetired = false;
        }
        unmapDxrUploadPointer(sDxrFallbackMetaUpload, sDxrFallbackMetaMapped);
        if (sDxrFallbackMetaUpload &&
            !retireD3D12ResourceFenceDeferredOrDrain(
                sDxrFallbackMetaUpload, 0u,
                mD3D12Device, mD3D12Queue,
                mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                mD3D12PresentCount, "dxr-rt-fallback-upload-retire"))
        {
            allRetired = false;
        }
        mRTReflectionGLHandle = nullptr;
        if (mRTReflectionSharedD3D12 &&
            !retireVoidD3D12ResourceFenceDeferredOrDrain(
                mRTReflectionSharedD3D12, 0u,
                mD3D12Device, mD3D12Queue,
                mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                mD3D12PresentCount, "dxr-rt-refl-retire"))
        {
            allRetired = false;
        }
        mRTShadowGLHandle = nullptr;
        if (mRTShadowSharedD3D12 &&
            !retireVoidD3D12ResourceFenceDeferredOrDrain(
                mRTShadowSharedD3D12, 0u,
                mD3D12Device, mD3D12Queue,
                mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                mD3D12PresentCount, "dxr-rt-shadow-retire"))
        {
            allRetired = false;
        }
        if (mRTDiffuseGiSharedD3D12 &&
            !retireVoidD3D12ResourceFenceDeferredOrDrain(
                mRTDiffuseGiSharedD3D12, 0u,
                mD3D12Device, mD3D12Queue,
                mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                mD3D12PresentCount, "dxr-rt-diffgi-retire"))
        {
            allRetired = false;
        }
        if (sDxrRestirDiResources.hasResources() &&
            !sDxrRestirDiResources.retireFenceSafe(
                mD3D12Device, mD3D12Queue,
                mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                mD3D12PresentCount))
        {
            allRetired = false;
        }
        if (sDxrRadCacheResources.hasResources() &&
            !sDxrRadCacheResources.retireFenceSafe(
                mD3D12Device, mD3D12Queue,
                mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                mD3D12PresentCount))
        {
            allRetired = false;
        }
        if (allRetired)
        {
            sLastBuiltTLASBuffer = nullptr;
            sLastBuiltTLASInstanceCount = 0u;
            sConsecutiveTlasUpdates = 0u;
            sHasLastTlasBuildCamPos = false;
            sLastBuiltMultiPartBlasAddrs.clear();
            sCachedMultiPartStaticSnap.invalidate();
            sDXRInstanceSliceSlot = 0;
            sDXRInstanceSliceFences = {};
            mRTTexWidth = 0;
            mRTTexHeight = 0;
            publishDxrBridgeTlasAndRtVramBytes(
                mTLASSize, mBLASSize, mRTReflectionSharedD3D12, mRTShadowSharedD3D12, mRTTexWidth, mRTTexHeight);
            return;
        }
    }
    if (mRTReflectionSharedD3D12 || mRTShadowSharedD3D12 || mRTDiffuseGiSharedD3D12 ||
        sDxrRestirDiResources.hasResources() ||
        sDxrRadCacheResources.hasResources() ||
        sDynamicSkinnedBLASBuffer || sDynamicSkinnedScratchBuffer ||
        !sDynamicSkinnedSliceBlasCache.empty() ||
        sSkinnedBlasSlabPool.hasAnyResources() ||
        sStaticArenaBLASBuffer || sStaticArenaScratchBuffer ||
        !sMultiPartStaticBlasCache.empty() ||
        sStaticBlasSlabPool.hasAnyResources() ||
        sStaticOmmSlabPool.hasAnyResources() ||
        sDxrCompactionRing.hasAnyResources() ||
        sDxrOmmBakeStagingRaw[0] || sDxrOmmBakeStagingRaw[1] || sDxrOmmBakeStagingRaw[2] ||
        sDxrOmmBakeStagingDescs[0] || sDxrOmmBakeStagingDescs[1] || sDxrOmmBakeStagingDescs[2] ||
        sDxrMultiPartMetaUpload[0] || sDxrMultiPartExtrasUpload[0] ||
        sDxrMultiPartMetaUpload[1] || sDxrMultiPartExtrasUpload[1] ||
        sDxrMultiPartMetaUpload[2] || sDxrMultiPartExtrasUpload[2] ||
        sDxrBindlessCbUpload || sDxrFallbackMetaUpload)
    {
        if (!waitBridgeD3D12QueueForRelease(
                mD3D12Device, mD3D12Queue,
                mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                mD3D12PresentCount, "dxr-rt-resource-release"))
        {
            return;
        }
    }

    releaseDynamicSkinnedBLASResourcesAssumedDrained();
    releaseDxrBindlessResourcesAssumedDrained(false);
    sDxrRestirDiResources.releaseAssumedDrained();
    sDxrRadCacheResources.releaseAssumedDrained();

    destroySharedD3D12GLTexture(mRTReflectionSharedD3D12, mRTReflectionGL, mRTReflectionGLHandle);

    firedodoInvalidatePrevFrameDxrShadowMaskResource();
    destroySharedD3D12GLTexture(mRTShadowSharedD3D12, mRTShadowGL, mRTShadowGLHandle);
    if (mRTDiffuseGiSharedD3D12)
    {
        reinterpret_cast<ID3D12Resource*>(mRTDiffuseGiSharedD3D12)->Release();
        mRTDiffuseGiSharedD3D12 = nullptr;
    }

    sDXRInstanceSliceSlot = 0;
    sDXRInstanceSliceFences = {};
    mRTTexWidth = 0;
    mRTTexHeight = 0;
}

bool FiredodoRenderBridge::buildSceneBVH()
{
    if (!mD3D12Device5 || !mD3D12CommandList4)
    {
        return false;
    }

    ID3D12Device5* dev5 = reinterpret_cast<ID3D12Device5*>(mD3D12Device5);
    ID3D12GraphicsCommandList4* cmdList4 = reinterpret_cast<ID3D12GraphicsCommandList4*>(mD3D12CommandList4);
    ID3D12CommandQueue* queue = reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue);

    if (!dev5 || !cmdList4 || !queue)
    {
        return false;
    }

    struct RTVertex
    {
        float pos[3];
        float normal[3];
        float uv[2];
    };

    static const RTVertex sCubeVertices[] = {
        // Front face (Z = +1)
        { {-1.0f, -1.0f,  1.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f} },
        { { 1.0f, -1.0f,  1.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f} },
        { { 1.0f,  1.0f,  1.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f} },
        { {-1.0f,  1.0f,  1.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f} },
        // Back face (Z = -1)
        { {-1.0f, -1.0f, -1.0f}, {0.0f, 0.0f, -1.0f}, {1.0f, 1.0f} },
        { {-1.0f,  1.0f, -1.0f}, {0.0f, 0.0f, -1.0f}, {1.0f, 0.0f} },
        { { 1.0f,  1.0f, -1.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f} },
        { { 1.0f, -1.0f, -1.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f} },
        // Top face (Y = +1)
        { {-1.0f,  1.0f, -1.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 1.0f} },
        { {-1.0f,  1.0f,  1.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f} },
        { { 1.0f,  1.0f,  1.0f}, {0.0f, 1.0f, 0.0f}, {1.0f, 0.0f} },
        { { 1.0f,  1.0f, -1.0f}, {0.0f, 1.0f, 0.0f}, {1.0f, 1.0f} },
        // Bottom face (Y = -1)
        { {-1.0f, -1.0f, -1.0f}, {0.0f, -1.0f, 0.0f}, {0.0f, 0.0f} },
        { { 1.0f, -1.0f, -1.0f}, {0.0f, -1.0f, 0.0f}, {1.0f, 0.0f} },
        { { 1.0f, -1.0f,  1.0f}, {0.0f, -1.0f, 0.0f}, {1.0f, 1.0f} },
        { {-1.0f, -1.0f,  1.0f}, {0.0f, -1.0f, 0.0f}, {0.0f, 1.0f} },
        // Right face (X = +1)
        { { 1.0f, -1.0f, -1.0f}, {1.0f, 0.0f, 0.0f}, {1.0f, 1.0f} },
        { { 1.0f,  1.0f, -1.0f}, {1.0f, 0.0f, 0.0f}, {1.0f, 0.0f} },
        { { 1.0f,  1.0f,  1.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f} },
        { { 1.0f, -1.0f,  1.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f} },
        // Left face (X = -1)
        { {-1.0f, -1.0f, -1.0f}, {-1.0f, 0.0f, 0.0f}, {0.0f, 1.0f} },
        { {-1.0f, -1.0f,  1.0f}, {-1.0f, 0.0f, 0.0f}, {1.0f, 1.0f} },
        { {-1.0f,  1.0f,  1.0f}, {-1.0f, 0.0f, 0.0f}, {1.0f, 0.0f} },
        { {-1.0f,  1.0f, -1.0f}, {-1.0f, 0.0f, 0.0f}, {0.0f, 0.0f} }
    };

    static const UINT32 sCubeIndices[] = {
        0, 1, 2,  0, 2, 3,       // Front
        4, 5, 6,  4, 6, 7,       // Back
        8, 9, 10, 8, 10, 11,     // Top
        12, 13, 14, 12, 14, 15,  // Bottom
        16, 17, 18, 16, 18, 19,  // Right
        20, 21, 22, 20, 22, 23   // Left
    };

    const UINT vertexBufferSize = sizeof(sCubeVertices);
    const UINT indexBufferSize = sizeof(sCubeIndices);
    const D3D12_RANGE emptyReadRange = { 0, 0 };

    D3D12_HEAP_PROPERTIES uploadHeap = {};
    uploadHeap.Type = D3D12_HEAP_TYPE_UPLOAD;

    D3D12_RESOURCE_DESC vtxBufferDesc = {};
    vtxBufferDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    vtxBufferDesc.Width = vertexBufferSize;
    vtxBufferDesc.Height = 1;
    vtxBufferDesc.DepthOrArraySize = 1;
    vtxBufferDesc.MipLevels = 1;
    vtxBufferDesc.SampleDesc.Count = 1;
    vtxBufferDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    if (!mMeshVertexBuffer)
    {
        ID3D12Resource* vtxRes = nullptr;
        HRESULT hr = dev5->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &vtxBufferDesc,
                                                  D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                  __uuidof(ID3D12Resource), reinterpret_cast<void**>(&vtxRes));
        if (FAILED(hr) || !vtxRes)
        {
            LL_WARNS("Firedodo") << "buildSceneBVH: Failed to create vertex buffer." << LL_ENDL;
            return false;
        }
        void* pData = nullptr;
        if (SUCCEEDED(vtxRes->Map(0, &emptyReadRange, &pData)) && pData)
        {
            memcpy(pData, sCubeVertices, vertexBufferSize);
            vtxRes->Unmap(0, nullptr);
        }
        (void)vtxRes->SetName(L"Firedodo_DxrBootstrapVertexUpload");
        mMeshVertexBuffer = vtxRes;
    }

    D3D12_RESOURCE_DESC idxBufferDesc = vtxBufferDesc;
    idxBufferDesc.Width = indexBufferSize;

    if (!mMeshIndexBuffer)
    {
        ID3D12Resource* idxRes = nullptr;
        HRESULT hr = dev5->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &idxBufferDesc,
                                                  D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                  __uuidof(ID3D12Resource), reinterpret_cast<void**>(&idxRes));
        if (FAILED(hr) || !idxRes)
        {
            LL_WARNS("Firedodo") << "buildSceneBVH: Failed to create index buffer." << LL_ENDL;
            return false;
        }
        void* pData = nullptr;
        if (SUCCEEDED(idxRes->Map(0, &emptyReadRange, &pData)) && pData)
        {
            memcpy(pData, sCubeIndices, indexBufferSize);
            idxRes->Unmap(0, nullptr);
        }
        (void)idxRes->SetName(L"Firedodo_DxrBootstrapIndexUpload");
        mMeshIndexBuffer = idxRes;
    }

    ID3D12Resource* vtxBuf = reinterpret_cast<ID3D12Resource*>(mMeshVertexBuffer);
    ID3D12Resource* idxBuf = reinterpret_cast<ID3D12Resource*>(mMeshIndexBuffer);

    D3D12_RAYTRACING_GEOMETRY_DESC geomDesc = {};
    geomDesc.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
    geomDesc.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
    geomDesc.Triangles.VertexBuffer.StartAddress = vtxBuf->GetGPUVirtualAddress();
    geomDesc.Triangles.VertexBuffer.StrideInBytes = sizeof(RTVertex);
    geomDesc.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
    geomDesc.Triangles.VertexCount = sizeof(sCubeVertices) / sizeof(RTVertex);
    geomDesc.Triangles.IndexBuffer = idxBuf->GetGPUVirtualAddress();
    geomDesc.Triangles.IndexFormat = DXGI_FORMAT_R32_UINT;
    geomDesc.Triangles.IndexCount = sizeof(sCubeIndices) / sizeof(UINT32);

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS blasInputs = {};
    blasInputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
    blasInputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE |
                       D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE;
    blasInputs.NumDescs = 1;
    blasInputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    blasInputs.pGeometryDescs = &geomDesc;

    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO blasPrebuildInfo = {};
    dev5->GetRaytracingAccelerationStructurePrebuildInfo(&blasInputs, &blasPrebuildInfo);

    mInstanceCount = 4;
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS tlasInputs = {};
    tlasInputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
    tlasInputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE |
                       D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE;
    tlasInputs.NumDescs = mInstanceCount;
    tlasInputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;

    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO tlasPrebuildInfo = {};
    dev5->GetRaytracingAccelerationStructurePrebuildInfo(&tlasInputs, &tlasPrebuildInfo);

    UINT64 maxScratchSize = std::max({
        blasPrebuildInfo.ScratchDataSizeInBytes,
        tlasPrebuildInfo.ScratchDataSizeInBytes,
        tlasPrebuildInfo.UpdateScratchDataSizeInBytes});
    maxScratchSize = (maxScratchSize + 255) & ~255ULL;
    if (maxScratchSize < 65536) maxScratchSize = 65536;

    D3D12_HEAP_PROPERTIES defaultHeap = {};
    defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;

    D3D12_RESOURCE_DESC scratchDesc = {};
    scratchDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    scratchDesc.Width = maxScratchSize;
    scratchDesc.Height = 1;
    scratchDesc.DepthOrArraySize = 1;
    scratchDesc.MipLevels = 1;
    scratchDesc.SampleDesc.Count = 1;
    scratchDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    scratchDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

    if (!mScratchBuffer)
    {
        ID3D12Resource* scratchRes = nullptr;
        HRESULT hr = dev5->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &scratchDesc,
                                                  D3D12_RESOURCE_STATE_COMMON, nullptr,
                                                  __uuidof(ID3D12Resource), reinterpret_cast<void**>(&scratchRes));
        if (FAILED(hr) || !scratchRes)
        {
            LL_WARNS("Firedodo") << "buildSceneBVH: Failed to create scratch buffer." << LL_ENDL;
            return false;
        }
        (void)scratchRes->SetName(L"Firedodo_DxrTlasScratch");
        mScratchBuffer = scratchRes;
        sDxrTlasScratchCapBytes = maxScratchSize;
    }

    UINT64 alignedBLASSize = (blasPrebuildInfo.ResultDataMaxSizeInBytes + 255) & ~255ULL;
    if (alignedBLASSize < 65536) alignedBLASSize = 65536;
    mBLASSize = alignedBLASSize;
    D3D12_RESOURCE_DESC blasBufDesc = scratchDesc;
    blasBufDesc.Width = alignedBLASSize;

    if (!mBLASBuffer)
    {
        ID3D12Resource* blasRes = nullptr;
        HRESULT hr = dev5->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &blasBufDesc,
                                                  D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, nullptr,
                                                  __uuidof(ID3D12Resource), reinterpret_cast<void**>(&blasRes));
        if (FAILED(hr) || !blasRes)
        {
            LL_WARNS("Firedodo") << "buildSceneBVH: Failed to create BLAS buffer." << LL_ENDL;
            return false;
        }
        (void)blasRes->SetName(L"Firedodo_DxrBootstrapBlas");
        mBLASBuffer = blasRes;
    }

    UINT64 alignedTLASSize = (tlasPrebuildInfo.ResultDataMaxSizeInBytes + 255) & ~255ULL;
    if (alignedTLASSize < 65536) alignedTLASSize = 65536;
    mTLASSize = alignedTLASSize;
    D3D12_RESOURCE_DESC tlasBufDesc = scratchDesc;
    tlasBufDesc.Width = alignedTLASSize;

    if (!mTLASBuffer)
    {
        ID3D12Resource* tlasRes = nullptr;
        HRESULT hr = dev5->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &tlasBufDesc,
                                                  D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, nullptr,
                                                  __uuidof(ID3D12Resource), reinterpret_cast<void**>(&tlasRes));
        if (FAILED(hr) || !tlasRes)
        {
            LL_WARNS("Firedodo") << "buildSceneBVH: Failed to create TLAS buffer." << LL_ENDL;
            return false;
        }
        (void)tlasRes->SetName(L"Firedodo_DxrSceneTlas");
        mTLASBuffer = tlasRes;
    }

    constexpr UINT kDXRInstanceSliceCount = 3;
    UINT instanceSliceStride = sizeof(D3D12_RAYTRACING_INSTANCE_DESC) * mInstanceCount;
    instanceSliceStride = (instanceSliceStride + 255U) & ~255U;
    UINT instanceBufferSize = instanceSliceStride * kDXRInstanceSliceCount;

    D3D12_RESOURCE_DESC instBufDesc = vtxBufferDesc;
    instBufDesc.Width = instanceBufferSize;

    if (!mInstanceDescBuffer)
    {
        ID3D12Resource* instRes = nullptr;
        HRESULT hr = dev5->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &instBufDesc,
                                                  D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                  __uuidof(ID3D12Resource), reinterpret_cast<void**>(&instRes));
        if (FAILED(hr) || !instRes)
        {
            LL_WARNS("Firedodo") << "buildSceneBVH: Failed to create instance desc buffer." << LL_ENDL;
            return false;
        }
        (void)instRes->SetName(L"Firedodo_DxrInstanceDescUpload");
        mInstanceDescBuffer = instRes;
    }

    const NativeCutoverGBufferAndVelocitySnapshot initialNativeGBuf{};
    const std::uint32_t initialSkinnedTriVerts = prepareDynamicSkinnedBLASResources(
        false,
        dev5,
        initialNativeGBuf.skinnedVbRes,
        initialNativeGBuf.skinnedVertexCount,
        nullptr,
        0u,
        mD3D12Device, mD3D12Queue,
        mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
        mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
        mD3D12PresentCount);

    ID3D12CommandAllocator* alloc = acquireAndResetD3D12MainCommandAllocator(
        mD3D12Allocators, mD3D12FrameSlot, mD3D12Fence, mD3D12FenceEvent);
    if (!alloc)
    {
        return false;
    }

    ID3D12Resource* blasRes = reinterpret_cast<ID3D12Resource*>(mBLASBuffer);
    ID3D12Resource* instRes = reinterpret_cast<ID3D12Resource*>(mInstanceDescBuffer);
    const bool bindInitialSkinnedBlas =
        (initialSkinnedTriVerts >= 3u && sDynamicSkinnedBLASBuffer != nullptr);
    const D3D12_GPU_VIRTUAL_ADDRESS slot3InitialBlasAddr = bindInitialSkinnedBlas
        ? sDynamicSkinnedBLASBuffer->GetGPUVirtualAddress()
        : blasRes->GetGPUVirtualAddress();

    uint8_t* pInstBytes = mapDxrUploadPersistent(instRes, sDxrInstanceDescMapped);
    if (pInstBytes)
    {
        for (UINT slice = 0; slice < kDXRInstanceSliceCount; ++slice)
        {
            D3D12_RAYTRACING_INSTANCE_DESC* pInstData = reinterpret_cast<D3D12_RAYTRACING_INSTANCE_DESC*>(
                pInstBytes + static_cast<size_t>(slice) * instanceSliceStride);
            for (UINT i = 0; i < mInstanceCount; ++i)
            {
                pInstData[i] = {};
                pInstData[i].Transform[0][0] = (i == 0) ? 32.0f : 1.0f;
                pInstData[i].Transform[1][1] = (i == 0) ? 0.05f : 1.0f;
                pInstData[i].Transform[2][2] = (i == 0) ? 32.0f : 1.0f;
                pInstData[i].Transform[0][3] = (i == 1) ? 2.0f : 0.0f;
                pInstData[i].Transform[1][3] = (i == 0) ? -0.5f : ((i == 3 && bindInitialSkinnedBlas) ? 0.0f : 1.0f);
                pInstData[i].Transform[2][3] = 0.0f;
                pInstData[i].InstanceID = i;
                pInstData[i].InstanceMask = 0xFF;
                pInstData[i].InstanceContributionToHitGroupIndex = 0;
                pInstData[i].Flags = (i == 3 && bindInitialSkinnedBlas)
                    ? D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_CULL_DISABLE
                    : D3D12_RAYTRACING_INSTANCE_FLAG_NONE;
                pInstData[i].AccelerationStructure = (i == 3)
                    ? slot3InitialBlasAddr
                    : blasRes->GetGPUVirtualAddress();
            }
        }
    }
    sDXRInstanceSliceSlot = 0;
    sDXRInstanceSliceFences = {};

    cmdList4->Reset(alloc, nullptr);

    ID3D12Resource* scratchRes = reinterpret_cast<ID3D12Resource*>(mScratchBuffer);
    ID3D12Resource* tlasRes = reinterpret_cast<ID3D12Resource*>(mTLASBuffer);

    // Build BLAS
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC blasBuildDesc = {};
    blasBuildDesc.Inputs = blasInputs;
    blasBuildDesc.DestAccelerationStructureData = blasRes->GetGPUVirtualAddress();
    blasBuildDesc.ScratchAccelerationStructureData = scratchRes->GetGPUVirtualAddress();

    cmdList4->BuildRaytracingAccelerationStructure(&blasBuildDesc, 0, nullptr);

    // R78: Synchronize both blasRes AND scratchRes before TLAS build reuses scratchRes.
    D3D12_RESOURCE_BARRIER blasUavBarriers[2] = {};
    blasUavBarriers[0].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    blasUavBarriers[0].UAV.pResource = blasRes;
    blasUavBarriers[1].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    blasUavBarriers[1].UAV.pResource = scratchRes;
    cmdList4->ResourceBarrier(2, blasUavBarriers);

    D3D12_RESOURCE_BARRIER uavBarrier = {};
    uavBarrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;

    if (bindInitialSkinnedBlas)
    {
        (void)recordDynamicSkinnedBLASBuildOrUpdate(
            cmdList4, initialNativeGBuf.skinnedVbRes, initialSkinnedTriVerts, nullptr, 0u);
    }

    // Build TLAS
    tlasInputs.InstanceDescs = instRes->GetGPUVirtualAddress();
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC tlasBuildDesc = {};
    tlasBuildDesc.Inputs = tlasInputs;
    tlasBuildDesc.DestAccelerationStructureData = tlasRes->GetGPUVirtualAddress();
    tlasBuildDesc.ScratchAccelerationStructureData = scratchRes->GetGPUVirtualAddress();

    cmdList4->BuildRaytracingAccelerationStructure(&tlasBuildDesc, 0, nullptr);

    uavBarrier.UAV.pResource = tlasRes;
    cmdList4->ResourceBarrier(1, &uavBarrier);
    sLastBuiltTLASSlot0BLASAddress = blasRes->GetGPUVirtualAddress();
    sLastBuiltTLASSlot3BLASAddress = slot3InitialBlasAddr;
    sLastBuiltTLASSkinnedTriVerts = bindInitialSkinnedBlas ? initialSkinnedTriVerts : 0u;

    if (FAILED(cmdList4->Close()))
    {
        return false;
    }

    ID3D12CommandList* lists[] = { cmdList4 };
    queue->ExecuteCommandLists(1, lists);

    recordD3D12MainCommandAllocatorFence(mD3D12FrameSlot, mD3D12Queue, mD3D12Fence, mD3D12FenceValue);
    sDXRInstanceSliceFences[0] = mD3D12FenceValue;
    if (reinterpret_cast<ID3D12Fence*>(mD3D12Fence)->GetCompletedValue() < mD3D12FenceValue)
    {
        firedodo_d3d12_cutover::NativeSceneCpuPhaseScope waitCpu(
            firedodo_d3d12_cutover::activeNativeSceneCpuProbeForTest(),
            firedodo_d3d12_cutover::NativeSceneCpuPhase::DxrWaitBootstrapBvh);
        reinterpret_cast<ID3D12Fence*>(mD3D12Fence)->SetEventOnCompletion(mD3D12FenceValue, mD3D12FenceEvent);
        WaitForSingleObject(mD3D12FenceEvent, 100);
    }

    publishDxrBridgeTlasAndRtVramBytes(
        mTLASSize, mBLASSize, mRTReflectionSharedD3D12, mRTShadowSharedD3D12, mRTTexWidth, mRTTexHeight);
    LL_INFOS("Firedodo") << "Hardware BVH built on RTX RT Cores: BLAS ("
                         << (mBLASSize >> 10) << " KB), TLAS ("
                         << (mTLASSize >> 10) << " KB), "
                         << mInstanceCount << " instances." << LL_ENDL;
    return true;
}

bool FiredodoRenderBridge::dispatchRayTracing(const Firedodo3DGuidancePack& pack)
{
    using CpuPhase = firedodo_d3d12_cutover::NativeSceneCpuPhase;
    using firedodo_d3d12_cutover::NativeSceneCpuPhaseScope;
    const auto* cpuProbe = firedodo_d3d12_cutover::activeNativeSceneCpuProbeForTest();
    NativeSceneCpuPhaseScope dispatchCpu(cpuProbe, CpuPhase::DxrDispatch);
    NativeSceneCpuPhaseScope inputCpu(cpuProbe, CpuPhase::DxrInputSetup);
    mNativeRrReflectionSubmission = 0u;
    sDxrLastCompactedCount = 0u;
    (void)firedodoFinishPendingAsyncDxrComputeOnDirectQueue();
    if (!mD3D12SwapChainActive)
    {
        mDXRActive = false;
        return false;
    }
    const bool isFullCutover = firedodoIsNativeD3D12FullCutoverActive();
    const bool snapshotPass = tActiveBridgeRenderPacket
        ? (tActiveBridgeRenderPacket->camera.cubeSnapshot ||
           tActiveBridgeRenderPacket->camera.snapshot ||
           tActiveBridgeRenderPacket->camera.reflectionRender ||
           tActiveBridgeRenderPacket->camera.shadowRender ||
           tActiveBridgeRenderPacket->camera.impostorRender ||
           tActiveBridgeRenderPacket->camera.renderingHUDs ||
           (!isFullCutover && tActiveBridgeRenderPacket->camera.curCameraId != static_cast<std::uint32_t>(LLViewerCamera::CAMERA_WORLD)))
        : (gCubeSnapshot || gSnapshot || LLPipeline::sReflectionRender ||
           LLPipeline::sShadowRender || LLPipeline::sImpostorRender || LLPipeline::sRenderingHUDs ||
           (!isFullCutover && LLViewerCamera::sCurCameraID != LLViewerCamera::CAMERA_WORLD));
    if (snapshotPass)
    {
        return false;
    }
    sLastDxrRestirDiRes.store(nullptr, std::memory_order_release);
    sLastDxrDiffuseGiRes.store(nullptr, std::memory_order_release);
    if (!isDXREnabled() || firedodoIsNativeRtxBudgetSuppressed())
    {
        mDXRActive = false;
        const bool allowRetireNow =
            !isDXREnabled() ||
            (currentNativeRtxBudgetProbe() != nullptr) ||
            sAllowDxrCacheRetireWhileSuppressed.load(std::memory_order_relaxed);
        if (allowRetireNow)
        {
            if (hasAnyDxrAccelerationCaches())
            {
                if (currentNativeRtxBudgetProbe() == nullptr && isDXREnabled())
                {
                    sNativeRtxBudgetHysteresis.retiredCacheBytes = std::max<UINT64>(
                        sNativeRtxBudgetHysteresis.retiredCacheBytes,
                        estimateLiveDxrAccelerationCacheBytes());
                    sNativeRtxBudgetHysteresis.cachesRetiredInEpisode = true;
                }
            }
            if (hasAnyDxrAccelerationCaches() || mRTReflectionSharedD3D12 || mRTShadowSharedD3D12 ||
                sDxrRestirDiResources.hasResources() || sDxrRadCacheResources.hasResources())
            {
                releaseRTResources();
            }
            if (mTLASBuffer || mScratchBuffer || mInstanceDescBuffer)
            {
                firedodoRetireIdleDxrTlasScratchAndInstFenceSafe(
                    mTLASBuffer, mTLASSize, mScratchBuffer, mInstanceDescBuffer, mInstanceCount,
                    mD3D12Device, mD3D12Queue,
                    mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                    mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                    mD3D12PresentCount);
            }
            if (mDLSSRRFeature || mDLSSRROutputD3D12)
            {
                releaseDLSSRRResources();
            }
        }
        return false;
    }

    if (!mDXRSupported || !mD3D12Device5 || !mD3D12CommandList4)
    {
        mDXRActive = false;
        return false;
    }

    const bool worldStartedDxr = tActiveBridgeRenderPacket
        ? tActiveBridgeRenderPacket->camera.worldStarted
        : (LLStartUp::getStartupState() >= STATE_STARTED);
    if (isFullCutover && !worldStartedDxr)
    {
        mDXRActive = false;
        return false;
    }

    const NativeCutoverGBufferAndVelocitySnapshot nativeGBuf = queryActiveNativeCutoverGBufferAndVelocity();
    U32 w = 0u;
    U32 h = 0u;
    if (nativeGBuf.valid && nativeGBuf.depthRes)
    {
        w = nativeGBuf.width;
        h = nativeGBuf.height;
    }
    else if (pack.mDepthBuffer)
    {
        w = static_cast<U32>(pack.mDepthBuffer->getWidth());
        h = static_cast<U32>(pack.mDepthBuffer->getHeight());
    }
    else
    {
        mDXRActive = false;
        return false;
    }

    if (w < 64 || h < 64)
    {
        mDXRActive = false;
        return false;
    }

    if (!allocateRTResources(w, h))
    {
        sDxrSessionInitFailed.store(true, std::memory_order_release);
        mDXRActive = false;
        return false;
    }

    if (!mTLASBuffer || !mBLASBuffer || !mScratchBuffer || !mInstanceDescBuffer)
    {
        if (!buildSceneBVH())
        {
            sDxrSessionInitFailed.store(true, std::memory_order_release);
            mDXRActive = false;
            return false;
        }
    }

    ID3D12Device5* dev5 = reinterpret_cast<ID3D12Device5*>(mD3D12Device5);
    ID3D12Resource* instRes = reinterpret_cast<ID3D12Resource*>(mInstanceDescBuffer);
    ID3D12Resource* blasRes = reinterpret_cast<ID3D12Resource*>(mBLASBuffer);
    ID3D12Resource* tlasRes = reinterpret_cast<ID3D12Resource*>(mTLASBuffer);
    ID3D12Resource* scratchRes = reinterpret_cast<ID3D12Resource*>(mScratchBuffer);
    ID3D12Resource* vtxBuf = reinterpret_cast<ID3D12Resource*>(mMeshVertexBuffer);
    ID3D12Resource* idxBuf = reinterpret_cast<ID3D12Resource*>(mMeshIndexBuffer);
    ID3D12Resource* refl12 = reinterpret_cast<ID3D12Resource*>(mRTReflectionSharedD3D12);
    ID3D12Resource* shadow12 = reinterpret_cast<ID3D12Resource*>(mRTShadowSharedD3D12);
    ID3D12Resource* diffGi12 = reinterpret_cast<ID3D12Resource*>(mRTDiffuseGiSharedD3D12);
    ID3D12GraphicsCommandList4* const directCmdList4 = reinterpret_cast<ID3D12GraphicsCommandList4*>(mD3D12CommandList4);
    ID3D12CommandQueue* const queue = reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue);
    ID3D12CommandQueue* const directQueue = queue;

    if (!dev5 || !instRes || !blasRes || !tlasRes || !scratchRes ||
        !vtxBuf || !idxBuf || !refl12 || !shadow12 || !directCmdList4 || !directQueue)
    {
        mDXRActive = false;
        return false;
    }

    FiredodoDxrBindlessSceneV1 dxrScene = {};
    const bool hasBindlessScene =
        isFullCutover &&
        firedodoQueryDirectNativeDxrBindlessSceneV1(queue, refl12, shadow12, &dxrScene);
    std::vector<FiredodoDxrStaticPartV1> rawStaticParts;
    std::vector<FiredodoDxrStaticPartV1> staticParts;
    std::uint64_t queriedStaticSnapEpoch = 0u;
    std::size_t rawStaticPartCount = 0u;
    uint64_t staticPartsSerial = 0u;
    uint64_t staticPartsFence = 0u;
    ID3D12Resource* multiPartVb = nullptr;
    ID3D12Resource* multiPartIb = nullptr;
    if (hasBindlessScene)
    {
        if (!firedodoQueryDirectNativeDxrStaticSnapshotMetaV1(
                queue,
                &queriedStaticSnapEpoch,
                &rawStaticPartCount,
                &staticPartsSerial,
                &staticPartsFence,
                &multiPartVb,
                &multiPartIb))
        {
            rawStaticPartCount = 0u;
            queriedStaticSnapEpoch = 0u;
        }
    }
    std::vector<FiredodoDxrStaticPartV1> rawSkinnedParts;
    std::vector<FiredodoDxrStaticPartV1> skinnedParts;
    std::vector<std::uint64_t> skinnedSliceKeys;
    std::vector<std::uint64_t> skinnedPoseHashes;
    uint64_t skinnedPartsSerial = 0u;
    uint64_t skinnedPartsFence = 0u;
    ID3D12Resource* queriedSkinnedVb = nullptr;
    ID3D12Resource* queriedRiggedIb = nullptr;
    if (hasBindlessScene)
    {
        (void)firedodoQueryDirectNativeDxrSkinnedPartsV1(
            queue, &rawSkinnedParts, &skinnedSliceKeys, &skinnedPoseHashes,
            &skinnedPartsSerial, &skinnedPartsFence, &queriedSkinnedVb, &queriedRiggedIb);
    }

    auto* const bridgeFence = reinterpret_cast<ID3D12Fence*>(mD3D12Fence);
    if (!bridgeFence || mD3D12FenceValue >= UINT64_MAX - 4u)
    {
        mDXRActive = false;
        return false;
    }

    const U64 completedBridgeFence = bridgeFence->GetCompletedValue();
    const S32 nextInstanceSlice = (sDXRInstanceSliceSlot + 1) % 3;
    if (!firedodo_dxr_static::fenceHasRetired(completedBridgeFence, sDXRInstanceSliceFences[nextInstanceSlice]))
    {
        mDXRActive = false;
        return false;
    }
    inputCpu.finish();
    const std::uint64_t curDxrSubmitSerial = ++sDxrCompactionSubmitCounter;

    NativeSceneCpuPhaseScope skinnedPrepareCpu(cpuProbe, CpuPhase::DxrSkinnedBlasPrepare);
    std::vector<std::size_t> skinnedCacheIndices;
    std::vector<SkinnedBlasOp> skinnedBlasOps;
    std::uint32_t skinnedRebuiltCount = 0u;
    std::uint32_t skinnedRefittedCount = 0u;
    std::uint32_t skinnedReusedCount = 0u;
    std::uint32_t skinnedRetiredCount = 0u;
    UINT64 maxSkinnedScratchBytes = 0u;
    const bool hasSkinnedCandidates =
        hasBindlessScene && !rawSkinnedParts.empty() && queriedSkinnedVb && queriedRiggedIb;
    const bool useSkinnedMultiPartBlas = prepareMultiPartDynamicSkinnedBLASResources(
        hasSkinnedCandidates ? dev5 : nullptr,
        hasSkinnedCandidates ? queriedSkinnedVb : nullptr,
        hasSkinnedCandidates ? queriedRiggedIb : nullptr,
        rawSkinnedParts,
        skinnedSliceKeys,
        skinnedPoseHashes,
        pack.mCameraPosition,
        completedBridgeFence,
        mD3D12Device, mD3D12Queue,
        mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
        mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
        mD3D12PresentCount,
        skinnedParts,
        skinnedCacheIndices,
        skinnedBlasOps,
        skinnedRebuiltCount,
        skinnedRefittedCount,
        skinnedReusedCount,
        skinnedRetiredCount,
        maxSkinnedScratchBytes) &&
        !skinnedParts.empty() &&
        (skinnedCacheIndices.size() == skinnedParts.size());
    skinnedPrepareCpu.finish();

    NativeSceneCpuPhaseScope staticPrepareCpu(cpuProbe, CpuPhase::DxrStaticBlasPrepare);
    const bool isMultiPartStatic = hasBindlessScene &&
        ((rawStaticPartCount >= 2u) || (useSkinnedMultiPartBlas && rawStaticPartCount >= 1u)) &&
        multiPartVb && multiPartIb;
    std::vector<std::size_t> multiPartCacheIndices;
    std::vector<D3D12_GPU_VIRTUAL_ADDRESS> multiPartBlasAddrs;
    bool anyMultiPartNeedsBuild = false;
    bool multiPartTlasGrew = false;
    UINT64 maxStaticScratchBytes = 0u;

    const firedodo_dxr_static::GeometryRange staticRange{
        dxrScene.staticFirstIndex, dxrScene.staticIndexCount, dxrScene.staticBaseVertex,
        dxrScene.staticVertexCount, dxrScene.staticContentRevision};
    std::uint32_t staticVerts = 0u;
    std::uint32_t staticIndices = 0u;
    bool useStaticArenaBlas = false;
    bool reusedCachedStaticSnap = false;
    const std::vector<FiredodoDxrStaticPartV1>* activeStaticPartsPtr = &staticParts;
    const std::vector<std::size_t>* activeStaticCacheIndicesPtr = &multiPartCacheIndices;
    D3D12_GPU_VIRTUAL_ADDRESS desiredSlot0BlasAddr = blasRes->GetGPUVirtualAddress();
    ID3D12Resource* activeStaticVb = dxrScene.staticVbResource;
    ID3D12Resource* activeStaticIb = dxrScene.staticIbResource;

    struct PendingBlasCompactionCopy
    {
        std::size_t cacheIdx = 0u;
        DxrBlasAllocation oldAlloc{};
        DxrBlasAllocation newAlloc{};
        D3D12_GPU_VIRTUAL_ADDRESS srcGpuVa = 0ULL;
        D3D12_GPU_VIRTUAL_ADDRESS dstGpuVa = 0ULL;
    };
    std::vector<PendingBlasCompactionCopy> pendingCompactions;
    auto rollbackPendingCompactions = [&]() noexcept
    {
        if (pendingCompactions.empty())
        {
            return;
        }
        for (auto& c : pendingCompactions)
        {
            if (c.cacheIdx < sMultiPartStaticBlasCache.size())
            {
                auto& entry = sMultiPartStaticBlasCache[c.cacheIdx];
                if (entry.alloc.gpuVa == c.dstGpuVa)
                {
                    entry.alloc = c.oldAlloc;
                    entry.compactionState = StaticBlasCompactionState::Compacting;
                }
            }
            if (sCachedMultiPartStaticSnap.snapshotEpoch != 0u)
            {
                for (std::size_t pi = 0u; pi < sCachedMultiPartStaticSnap.cacheIndices.size(); ++pi)
                {
                    if (sCachedMultiPartStaticSnap.cacheIndices[pi] == c.cacheIdx)
                    {
                        if (pi < sCachedMultiPartStaticSnap.packedBlasAddrs.size())
                        {
                            sCachedMultiPartStaticSnap.packedBlasAddrs[pi] = c.srcGpuVa;
                        }
                        if (pi < sCachedMultiPartStaticSnap.packedStaticInstDescs.size())
                        {
                            sCachedMultiPartStaticSnap.packedStaticInstDescs[pi].AccelerationStructure = c.srcGpuVa;
                        }
                    }
                }
            }
            (void)sStaticBlasSlabPool.freeAllocation(
                c.newAlloc, 0u, false, 0u,
                mD3D12Device, mD3D12Queue,
                mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                mD3D12PresentCount, "dxr-blas-compact-rollback", 0u);
        }
        ++sMultiPartBlasCacheMutationEpoch;
        if (sCachedMultiPartStaticSnap.snapshotEpoch != 0u)
        {
            if (++sNextDxrInstDescRev == 0u) sNextDxrInstDescRev = 1u;
            sCachedMultiPartStaticSnap.instDescRev = sNextDxrInstDescRev;
            sCachedMultiPartStaticSnap.blasCacheMutationEpoch = sMultiPartBlasCacheMutationEpoch;
        }
        invalidateDxrPerSliceUploadCaches();
        pendingCompactions.clear();
    };

    if (isMultiPartStatic && !sMultiPartStaticBlasCache.empty())
    {
        const UINT64 asyncCompletedFence =
            sAsyncDxrCompute.fence ? sAsyncDxrCompute.fence->GetCompletedValue() : 0u;
        for (UINT rSlot = 0u; rSlot < DxrBlasCompactionRing::kSlotCount; ++rSlot)
        {
            auto& ringSlot = sDxrCompactionRing.slots[rSlot];
            if (!ringSlot.pendingHarvest || ringSlot.items.empty() || !ringSlot.readback)
            {
                continue;
            }
            const bool bridgeRetired =
                (ringSlot.bridgeFence == 0u) ||
                (completedBridgeFence != UINT64_MAX && completedBridgeFence >= ringSlot.bridgeFence);
            const bool asyncRetired =
                (ringSlot.asyncDxrFence == 0u) ||
                !sAsyncDxrCompute.fence ||
                (asyncCompletedFence != UINT64_MAX && asyncCompletedFence >= ringSlot.asyncDxrFence);
            if (!bridgeRetired || !asyncRetired)
            {
                continue;
            }

            const UINT itemCount = static_cast<UINT>(ringSlot.items.size());
            const D3D12_RANGE readRange = {
                0u,
                static_cast<SIZE_T>(itemCount) * sizeof(D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_COMPACTED_SIZE_DESC)
            };
            const D3D12_RANGE emptyWrittenRange = { 0u, 0u };
            const D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_COMPACTED_SIZE_DESC* descs = nullptr;
            if (SUCCEEDED(ringSlot.readback->Map(0u, &readRange, reinterpret_cast<void**>(const_cast<D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_COMPACTED_SIZE_DESC**>(&descs)))) &&
                descs != nullptr)
            {
                for (UINT ii = 0u; ii < itemCount; ++ii)
                {
                    const auto& item = ringSlot.items[ii];
                    const UINT64 compactedSize = descs[ii].CompactedSizeInBytes;
                    const UINT64 alignedCompacted =
                        std::max<UINT64>(256ULL, (compactedSize + 255ULL) & ~255ULL);
                    for (auto& entry : sMultiPartStaticBlasCache)
                    {
                        if (entry.built &&
                            entry.alloc.valid() &&
                            entry.compactionState == StaticBlasCompactionState::PostbuildEmitted &&
                            sameDxrGeometryKey(entry.key, item.key) &&
                            entry.alloc.gpuVa == item.srcGpuVa)
                        {
                            if (compactedSize > 0ULL &&
                                compactedSize < (entry.alloc.byteSize * 7ULL) / 8ULL &&
                                alignedCompacted < entry.alloc.byteSize)
                            {
                                entry.compactedSizeBytes = alignedCompacted;
                                entry.compactionState = StaticBlasCompactionState::Compacting;
                            }
                            else
                            {
                                entry.compactedSizeBytes = compactedSize;
                                entry.compactionState = StaticBlasCompactionState::Skipped;
                            }
                            break;
                        }
                    }
                }
                ringSlot.readback->Unmap(0u, &emptyWrittenRange);
            }
            ringSlot.items.clear();
            ringSlot.pendingHarvest = false;
        }
    }

    // Wildfire R157 (PT Steg 3A): Ensure SM 6.9 OMM PSOs & baker are ready BEFORE static BLAS cold intake
    // so frame-1 foliage/cutout meshes immediately build with Hardware Opacity Micromaps.
    if (hasBindlessScene)
    {
        (void)ensureDxrBindlessComputePipeline(dev5);
    }
    const bool ommEnabledThisFrame = sDxrSm69OmmPsoActive && firedodoQueryDirectNativeDxrOpacityMicromapsEnabled();
    static bool sLastOmmEnabledForInstCache = false;
    const bool ommToggleChanged = (ommEnabledThisFrame != sLastOmmEnabledForInstCache);
    sLastOmmEnabledForInstCache = ommEnabledThisFrame;

    if (isMultiPartStatic)
    {
        const bool useInstCache = dxrInstanceCacheEnabled();
        if (tryReuseMultiPartStaticBLASResourcesFromSnapshot(
                dev5,
                multiPartVb,
                multiPartIb,
                queriedStaticSnapEpoch,
                rawStaticPartCount,
                completedBridgeFence,
                mD3D12Device, mD3D12Queue,
                mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                mD3D12PresentCount))
        {
            reusedCachedStaticSnap = true;
            useStaticArenaBlas = true;
            activeStaticVb = multiPartVb;
            activeStaticIb = multiPartIb;
            activeStaticPartsPtr = &sCachedMultiPartStaticSnap.admittedParts;
            activeStaticCacheIndicesPtr = &sCachedMultiPartStaticSnap.cacheIndices;
            staticVerts = sCachedMultiPartStaticSnap.sumVerts;
            staticIndices = sCachedMultiPartStaticSnap.sumIndices;
            const bool havePackedStaticCache =
                useInstCache &&
                sCachedMultiPartStaticSnap.packedBlasAddrs.size() == sCachedMultiPartStaticSnap.cacheIndices.size() &&
                sCachedMultiPartStaticSnap.packedStaticInstDescs.size() == sCachedMultiPartStaticSnap.admittedParts.size();
            if (havePackedStaticCache)
            {
                desiredSlot0BlasAddr = sCachedMultiPartStaticSnap.packedBlasAddrs[0];
                // Update distance-based foliage & OMM instance flags on alpha-cutout parts when camera moved > 0.5m or OMM toggled.
                if (!sCachedMultiPartStaticSnap.alphaCutPartIndices.empty() &&
                    (ommToggleChanged ||
                     !sCachedMultiPartStaticSnap.hasLastAlphaCutCamPos ||
                     (pack.mCameraPosition - sCachedMultiPartStaticSnap.lastAlphaCutCamPos).lengthSquared() > 0.25f))
                {
                    const float camX = pack.mCameraPosition.mV[0];
                    const float camY = pack.mCameraPosition.mV[1];
                    const float camZ = pack.mCameraPosition.mV[2];
                    bool anyFlagChanged = false;
                    for (std::uint32_t pi : sCachedMultiPartStaticSnap.alphaCutPartIndices)
                    {
                        const bool forceDistantFoliageOpaque =
                            extractStaticPartCamDistSq(sCachedMultiPartStaticSnap.admittedParts[pi], camX, camY, camZ) > (72.0f * 72.0f);
                        const std::size_t ci = sCachedMultiPartStaticSnap.cacheIndices[pi];
                        const MultiPartStaticBlasEntry* entryPtr =
                            (ci < sMultiPartStaticBlasCache.size()) ? &sMultiPartStaticBlasCache[ci] : nullptr;
                        const UINT newFlags = computeDxrStaticInstanceFlags(
                            sCachedMultiPartStaticSnap.admittedParts[pi],
                            entryPtr,
                            forceDistantFoliageOpaque,
                            ommEnabledThisFrame);
                        if (sCachedMultiPartStaticSnap.packedStaticInstDescs[pi].Flags != newFlags)
                        {
                            sCachedMultiPartStaticSnap.packedStaticInstDescs[pi].Flags = newFlags;
                            anyFlagChanged = true;
                        }
                    }
                    sCachedMultiPartStaticSnap.lastAlphaCutCamPos = pack.mCameraPosition;
                    sCachedMultiPartStaticSnap.hasLastAlphaCutCamPos = true;
                    if (anyFlagChanged)
                    {
                        if (++sNextDxrInstDescRev == 0u) sNextDxrInstDescRev = 1u;
                        sCachedMultiPartStaticSnap.instDescRev = sNextDxrInstDescRev;
                    }
                }
            }
            else
            {
                multiPartBlasAddrs.reserve(sCachedMultiPartStaticSnap.cacheIndices.size());
                for (std::size_t cacheIdx : sCachedMultiPartStaticSnap.cacheIndices)
                {
                    multiPartBlasAddrs.push_back(sMultiPartStaticBlasCache[cacheIdx].alloc.gpuVa);
                }
                desiredSlot0BlasAddr = multiPartBlasAddrs[0];
            }
        }
        else if (firedodoQueryDirectNativeDxrStaticPartsV1(
                     queue, &rawStaticParts, &staticPartsSerial, &staticPartsFence, &multiPartVb, &multiPartIb) &&
                 !rawStaticParts.empty() &&
                 prepareMultiPartStaticBLASResources(
                     dev5,
                     multiPartVb,
                     multiPartIb,
                     rawStaticParts,
                     pack.mCameraPosition,
                     completedBridgeFence,
                     mD3D12Device, mD3D12Queue,
                     mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                     mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                     mD3D12PresentCount,
                     staticParts,
                     multiPartCacheIndices,
                     anyMultiPartNeedsBuild,
                     maxStaticScratchBytes) &&
                 !staticParts.empty() &&
                 multiPartCacheIndices.size() == staticParts.size())
        {
            useStaticArenaBlas = true;
            activeStaticVb = multiPartVb;
            activeStaticIb = multiPartIb;
            multiPartBlasAddrs.reserve(staticParts.size());
            std::uint32_t maxEndVertCalc = 0u;
            std::uint32_t maxEndIdxCalc = 0u;
            for (std::size_t pi = 0u; pi < staticParts.size(); ++pi)
            {
                staticVerts += staticParts[pi].range.vertexCount;
                staticIndices += staticParts[pi].range.indexCount;
                const std::uint32_t bv =
                    static_cast<std::uint32_t>(std::max<std::int32_t>(0, staticParts[pi].range.baseVertex));
                maxEndVertCalc = std::max(maxEndVertCalc, bv + staticParts[pi].range.vertexCount);
                maxEndIdxCalc = std::max(maxEndIdxCalc, staticParts[pi].range.firstIndex + staticParts[pi].range.indexCount);
                multiPartBlasAddrs.push_back(
                    sMultiPartStaticBlasCache[multiPartCacheIndices[pi]].alloc.gpuVa);
            }
            desiredSlot0BlasAddr = multiPartBlasAddrs[0];
            if (queriedStaticSnapEpoch != 0u && !staticParts.empty())
            {
                try
                {
                    sCachedMultiPartStaticSnap.snapshotEpoch = queriedStaticSnapEpoch;
                    sCachedMultiPartStaticSnap.staticArenaGen = firedodoQueryDirectNativeStaticArenaGeneration();
                    sCachedMultiPartStaticSnap.staticArenaRecycleEpoch = firedodoQueryDirectNativeStaticArenaRecycleEpoch();
                    sCachedMultiPartStaticSnap.blasCacheMutationEpoch = sMultiPartBlasCacheMutationEpoch;
                    if (++sNextDxrInstDescRev == 0u) sNextDxrInstDescRev = 1u;
                    sCachedMultiPartStaticSnap.instDescRev = sNextDxrInstDescRev;
                    sCachedMultiPartStaticSnap.allBuiltConfirmed = !anyMultiPartNeedsBuild;
                    sCachedMultiPartStaticSnap.hasPendingColdParts = (staticParts.size() < rawStaticParts.size());
                    sCachedMultiPartStaticSnap.staticVb = multiPartVb;
                    sCachedMultiPartStaticSnap.staticIb = multiPartIb;
                    sCachedMultiPartStaticSnap.rawPartCount = rawStaticParts.size();
                    sCachedMultiPartStaticSnap.sumVerts = staticVerts;
                    sCachedMultiPartStaticSnap.sumIndices = staticIndices;
                    sCachedMultiPartStaticSnap.maxEndVert = maxEndVertCalc;
                    sCachedMultiPartStaticSnap.maxEndIdx = maxEndIdxCalc;
                    sCachedMultiPartStaticSnap.admittedParts = staticParts;
                    sCachedMultiPartStaticSnap.cacheIndices = multiPartCacheIndices;
                    sCachedMultiPartStaticSnap.packedBlasAddrs = multiPartBlasAddrs;
                    sCachedMultiPartStaticSnap.packedStaticInstDescs.resize(staticParts.size());
                    sCachedMultiPartStaticSnap.alphaCutPartIndices.clear();
                    sCachedMultiPartStaticSnap.packedMeta.resize(staticParts.size());
                    sCachedMultiPartStaticSnap.packedExtras.resize(staticParts.size() * 4u);
                    const float camX = pack.mCameraPosition.mV[0];
                    const float camY = pack.mCameraPosition.mV[1];
                    const float camZ = pack.mCameraPosition.mV[2];
                    for (std::size_t pi = 0u; pi < staticParts.size(); ++pi)
                    {
                        const auto& sp = staticParts[pi];
                        sCachedMultiPartStaticSnap.packedMeta[pi] = sp.instanceMeta;
                        std::memcpy(
                            &sCachedMultiPartStaticSnap.packedExtras[pi * 4u],
                            sp.hdrMaterialExtras,
                            sizeof(float) * 4u);
                        D3D12_RAYTRACING_INSTANCE_DESC desc = {};
                        const bool hasAlphaCut = (sp.instanceMeta.uvScaleAndCutoff[2] > 0.0f);
                        bool forceDistantFoliageOpaque = false;
                        if (hasAlphaCut)
                        {
                            sCachedMultiPartStaticSnap.alphaCutPartIndices.push_back(static_cast<std::uint32_t>(pi));
                            forceDistantFoliageOpaque =
                                extractStaticPartCamDistSq(sp, camX, camY, camZ) > (72.0f * 72.0f);
                        }
                        std::memcpy(desc.Transform, sp.worldTransform, sizeof(desc.Transform));
                        desc.InstanceID = static_cast<UINT>(pi);
                        // Wildfire R154c + R159f: 3-bit hardware RT InstanceMask:
                        //   bit 0 (0x01) = reflection/primary/bounce visibility
                        //   bit 1 (0x02) = sun shadow caster
                        //   bit 2 (0x04) = local punctual light shadow caster
                        // Compact lamp housings keep 0x03 (reflect + crisp sun shadow) without self-shadowing local lights.
                        desc.InstanceMask = sp.noShadowCaster
                            ? 0x01u
                            : (sp.noLocalLightShadowCaster ? 0x03u : 0x07u);
                        const std::size_t ci = multiPartCacheIndices[pi];
                        const MultiPartStaticBlasEntry* entryPtr =
                            (ci < sMultiPartStaticBlasCache.size()) ? &sMultiPartStaticBlasCache[ci] : nullptr;
                        desc.Flags = computeDxrStaticInstanceFlags(
                            sp, entryPtr, forceDistantFoliageOpaque, ommEnabledThisFrame);
                        desc.AccelerationStructure = multiPartBlasAddrs[pi];
                        sCachedMultiPartStaticSnap.packedStaticInstDescs[pi] = desc;
                    }
                    sCachedMultiPartStaticSnap.lastAlphaCutCamPos = pack.mCameraPosition;
                    sCachedMultiPartStaticSnap.hasLastAlphaCutCamPos = true;
                }
                catch (...)
                {
                    sCachedMultiPartStaticSnap.invalidate();
                }
            }
            else
            {
                sCachedMultiPartStaticSnap.invalidate();
            }
        }
        if (useStaticArenaBlas && !sMultiPartStaticBlasCache.empty())
        {
            constexpr std::uint32_t kMaxBlasCompactionsPerFrame = 8u;
            bool anyCompactedSnapPatched = false;
            for (std::size_t ci = 0u; ci < sMultiPartStaticBlasCache.size(); ++ci)
            {
                if (pendingCompactions.size() >= kMaxBlasCompactionsPerFrame)
                {
                    break;
                }
                auto& entry = sMultiPartStaticBlasCache[ci];
                if (!entry.built ||
                    !entry.alloc.valid() ||
                    entry.compactionState != StaticBlasCompactionState::Compacting ||
                    entry.builtDxrFrame == 0u ||
                    curDxrSubmitSerial < entry.builtDxrFrame + 3u ||
                    entry.compactedSizeBytes == 0ULL ||
                    entry.compactedSizeBytes >= entry.alloc.byteSize)
                {
                    continue;
                }
                // R87 (VRAM B2): Do not block static BLAS compaction on completedBridgeFence >= entry.lastSubmittedFence;
                // entry.lastSubmittedFence is updated every frame the part is visible, which permanently starved
                // compaction whenever the GPU ran 1-2 frames behind the CPU. Reading the immutable source BLAS in
                // CopyRaytracingAccelerationStructure(..., MODE_COMPACT) is legal concurrently with prior in-flight
                // TLAS reads, and comp.oldAlloc is retired fence-safely against this frame's submit fence (>= all prior).

                DxrBlasAllocation dstAlloc{};
                if (!sStaticBlasSlabPool.allocate(dev5, entry.compactedSizeBytes, dstAlloc) ||
                    !dstAlloc.valid() ||
                    dstAlloc.byteSize >= entry.alloc.byteSize)
                {
                    if (dstAlloc.valid())
                    {
                        (void)sStaticBlasSlabPool.freeAllocation(
                            dstAlloc, 0u, false, 0u,
                            mD3D12Device, mD3D12Queue,
                            mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                            mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                            mD3D12PresentCount, "dxr-blas-compact-skip", 0u);
                    }
                    entry.compactionState = StaticBlasCompactionState::Skipped;
                    continue;
                }

                PendingBlasCompactionCopy copyItem{};
                copyItem.cacheIdx = ci;
                copyItem.oldAlloc = entry.alloc;
                copyItem.newAlloc = dstAlloc;
                copyItem.srcGpuVa = entry.alloc.gpuVa;
                copyItem.dstGpuVa = dstAlloc.gpuVa;
                pendingCompactions.push_back(copyItem);

                entry.alloc = dstAlloc;
                entry.compactionState = StaticBlasCompactionState::Compacted;
                ++sMultiPartBlasCacheMutationEpoch;
                for (std::size_t pi = 0u;
                     pi < activeStaticCacheIndicesPtr->size() && pi < multiPartBlasAddrs.size();
                     ++pi)
                {
                    if ((*activeStaticCacheIndicesPtr)[pi] == ci)
                    {
                        multiPartBlasAddrs[pi] = dstAlloc.gpuVa;
                    }
                }
                if (sCachedMultiPartStaticSnap.snapshotEpoch != 0u)
                {
                    for (std::size_t pi = 0u; pi < sCachedMultiPartStaticSnap.cacheIndices.size(); ++pi)
                    {
                        if (sCachedMultiPartStaticSnap.cacheIndices[pi] == ci)
                        {
                            if (pi < sCachedMultiPartStaticSnap.packedBlasAddrs.size())
                            {
                                sCachedMultiPartStaticSnap.packedBlasAddrs[pi] = dstAlloc.gpuVa;
                            }
                            if (pi < sCachedMultiPartStaticSnap.packedStaticInstDescs.size())
                            {
                                sCachedMultiPartStaticSnap.packedStaticInstDescs[pi].AccelerationStructure = dstAlloc.gpuVa;
                            }
                            anyCompactedSnapPatched = true;
                        }
                    }
                }
            }
            if (anyCompactedSnapPatched)
            {
                if (++sNextDxrInstDescRev == 0u) sNextDxrInstDescRev = 1u;
                sCachedMultiPartStaticSnap.instDescRev = sNextDxrInstDescRev;
                sCachedMultiPartStaticSnap.blasCacheMutationEpoch = sMultiPartBlasCacheMutationEpoch;
            }
            if (!pendingCompactions.empty())
            {
                if (reusedCachedStaticSnap && useInstCache &&
                    !sCachedMultiPartStaticSnap.packedBlasAddrs.empty())
                {
                    desiredSlot0BlasAddr = sCachedMultiPartStaticSnap.packedBlasAddrs[0];
                }
                else if (!multiPartBlasAddrs.empty())
                {
                    desiredSlot0BlasAddr = multiPartBlasAddrs[0];
                }
            }
        }
    }
    else
    {
        if (!sMultiPartStaticBlasCache.empty() || sStaticBlasSlabPool.hasAnyResources())
        {
            tickStaticBlasCacheIdleFrame(
                completedBridgeFence,
                mD3D12Device, mD3D12Queue,
                mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                mD3D12PresentCount);
        }
        if (!useSkinnedMultiPartBlas)
        {
            const auto [sv, si] = prepareStaticArenaBLASResources(
                hasBindlessScene,
                dev5,
                dxrScene.staticVbResource,
                dxrScene.staticIbResource,
                staticRange,
                completedBridgeFence,
                mD3D12Device, mD3D12Queue,
                mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                mD3D12PresentCount);
            staticVerts = sv;
            staticIndices = si;
            useStaticArenaBlas = (staticVerts >= 3u && staticIndices >= 3u && sStaticArenaBLASBuffer != nullptr);
            desiredSlot0BlasAddr = useStaticArenaBlas
                ? sStaticArenaBLASBuffer->GetGPUVirtualAddress()
                : blasRes->GetGPUVirtualAddress();
        }
    }

    staticPrepareCpu.finish();
    NativeSceneCpuPhaseScope sceneResourcesCpu(cpuProbe, CpuPhase::DxrSceneResources);
    const UINT64 maxMultiPartScratchNeeded = std::max(maxStaticScratchBytes, maxSkinnedScratchBytes);
    if (maxMultiPartScratchNeeded > 0u)
    {
        if (!ensureSharedMultiPartBlasScratchBuffer(
                dev5,
                maxMultiPartScratchNeeded,
                mD3D12Device, mD3D12Queue,
                mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                mD3D12PresentCount) ||
            !sStaticArenaScratchBuffer)
        {
            rollbackPendingCompactions();
            mDXRActive = false;
            return false;
        }
    }

    const auto& activeStaticParts = *activeStaticPartsPtr;
    const auto& activeStaticCacheIndices = *activeStaticCacheIndicesPtr;
    const std::size_t activeStaticPartCount = (isMultiPartStatic && useStaticArenaBlas) ? activeStaticParts.size() : 0u;
    const std::size_t activeSkinnedPartCount = useSkinnedMultiPartBlas ? skinnedParts.size() : 0u;
    const bool useCombinedMultiPartTlas =
        (activeStaticPartCount + activeSkinnedPartCount) > 0u &&
        ((isMultiPartStatic && useStaticArenaBlas) || useSkinnedMultiPartBlas);
    const bool useCachedStaticFastPath =
        dxrInstanceCacheEnabled() &&
        reusedCachedStaticSnap &&
        activeStaticPartCount > 0u &&
        sCachedMultiPartStaticSnap.packedBlasAddrs.size() == activeStaticPartCount &&
        sCachedMultiPartStaticSnap.packedStaticInstDescs.size() == activeStaticPartCount;
    std::vector<D3D12_GPU_VIRTUAL_ADDRESS> curSkinnedBlasAddrs;
    if (useSkinnedMultiPartBlas)
    {
        curSkinnedBlasAddrs.reserve(activeSkinnedPartCount);
        for (std::size_t si = 0u; si < activeSkinnedPartCount; ++si)
        {
            curSkinnedBlasAddrs.push_back(
                sDynamicSkinnedSliceBlasCache[skinnedCacheIndices[si]].alloc.gpuVa);
        }
        if (!useCachedStaticFastPath)
        {
            multiPartBlasAddrs.reserve(activeStaticPartCount + activeSkinnedPartCount);
            multiPartBlasAddrs.insert(
                multiPartBlasAddrs.end(),
                curSkinnedBlasAddrs.begin(),
                curSkinnedBlasAddrs.end());
        }
    }

    if (useCombinedMultiPartTlas)
    {
        const std::size_t desiredTotalCap =
            std::max<std::size_t>(isMultiPartStatic ? rawStaticPartCount : activeStaticPartCount, activeStaticPartCount) +
            activeSkinnedPartCount + 16u;
        UINT neededTlasInstances = std::max<UINT>(4u, static_cast<UINT>(desiredTotalCap));
        if (neededTlasInstances > mInstanceCount)
        {
            // Pre-allocate 2x instance capacity headroom (min 512, power-of-two, bounded at 1M)
            // so minor avatar/instance churn in warm clubs avoids mid-frame TLAS reallocations.
            constexpr UINT kMaxTlasInstances = (1u << 20u);
            constexpr UINT64 kMaxTlasByteHeadroomAdd = 16ULL * 1024ULL * 1024ULL;
            const UINT headroomTarget = std::min<UINT>(
                kMaxTlasInstances,
                std::max<UINT>(512u, (neededTlasInstances <= (kMaxTlasInstances / 2u))
                    ? (neededTlasInstances * 2u)
                    : kMaxTlasInstances));
            UINT roundedInstances = 512u;
            while (roundedInstances < headroomTarget && roundedInstances < kMaxTlasInstances)
            {
                roundedInstances <<= 1u;
            }
            neededTlasInstances = std::max<UINT>(neededTlasInstances, roundedInstances);
            D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS tlasReqInputs = {};
            tlasReqInputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
            tlasReqInputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE |
                                  D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE;
            tlasReqInputs.NumDescs = neededTlasInstances;
            tlasReqInputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
            D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO tlasReqInfo = {};
            dev5->GetRaytracingAccelerationStructurePrebuildInfo(&tlasReqInputs, &tlasReqInfo);
            const UINT64 reqTlasBytes = std::max<UINT64>(65536ULL, (tlasReqInfo.ResultDataMaxSizeInBytes + 255ULL) & ~255ULL);
            const UINT64 tlasScratchNeed = std::max(
                tlasReqInfo.ScratchDataSizeInBytes,
                tlasReqInfo.UpdateScratchDataSizeInBytes);
            const UINT64 reqScratchBytes = std::max<UINT64>(65536ULL, (tlasScratchNeed + 255ULL) & ~255ULL);
            const UINT newSliceStride = (sizeof(D3D12_RAYTRACING_INSTANCE_DESC) * neededTlasInstances + 255U) & ~255U;
            const UINT64 reqInstBytes = static_cast<UINT64>(newSliceStride) * 3ULL;

            const UINT64 allocTlasBytes =
                (std::min<UINT64>(reqTlasBytes * 2ULL, reqTlasBytes + kMaxTlasByteHeadroomAdd) + 255ULL) & ~255ULL;
            const UINT64 allocScratchBytes =
                (std::min<UINT64>(reqScratchBytes * 2ULL, reqScratchBytes + kMaxTlasByteHeadroomAdd) + 255ULL) & ~255ULL;

            D3D12_HEAP_PROPERTIES defHeap = {};
            defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
            D3D12_HEAP_PROPERTIES upHeap = {};
            upHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
            // R78: Allocate & map new TLAS/scratch/instance buffers BEFORE retiring old ones so an
            // allocation failure never leaves mTLASBuffer/mScratchBuffer/mInstanceDescBuffer null.
            const bool needGrowTlas = (mTLASSize < reqTlasBytes);
            const bool needGrowScratch = (sDxrTlasScratchCapBytes < reqScratchBytes);
            ID3D12Resource* newTlasRes = nullptr;
            ID3D12Resource* newScratchRes = nullptr;
            ID3D12Resource* newInstRes = nullptr;
            uint8_t* newInstMapped = nullptr;
            bool resizeOk = true;
            if (needGrowTlas)
            {
                D3D12_RESOURCE_DESC d = {};
                d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                d.Width = allocTlasBytes;
                d.Height = 1u;
                d.DepthOrArraySize = 1u;
                d.MipLevels = 1u;
                d.SampleDesc.Count = 1u;
                d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
                resizeOk = SUCCEEDED(dev5->CreateCommittedResource(
                    &defHeap, D3D12_HEAP_FLAG_NONE, &d,
                    D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, nullptr,
                    __uuidof(ID3D12Resource), reinterpret_cast<void**>(&newTlasRes))) &&
                    newTlasRes != nullptr;
                if (resizeOk) (void)newTlasRes->SetName(L"Firedodo_DxrSceneTlas");
            }
            if (resizeOk && needGrowScratch)
            {
                D3D12_RESOURCE_DESC d = {};
                d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                d.Width = allocScratchBytes;
                d.Height = 1u;
                d.DepthOrArraySize = 1u;
                d.MipLevels = 1u;
                d.SampleDesc.Count = 1u;
                d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
                resizeOk = SUCCEEDED(dev5->CreateCommittedResource(
                    &defHeap, D3D12_HEAP_FLAG_NONE, &d,
                    D3D12_RESOURCE_STATE_COMMON, nullptr,
                    __uuidof(ID3D12Resource), reinterpret_cast<void**>(&newScratchRes))) &&
                    newScratchRes != nullptr;
                if (resizeOk) (void)newScratchRes->SetName(L"Firedodo_DxrTlasScratch");
            }
            // Always allocate a fresh mInstanceDescBuffer whenever mInstanceCount grows so
            // triple-buffered slice stride boundaries never shift in-place over in-flight GPU slices.
            if (resizeOk)
            {
                D3D12_RESOURCE_DESC d = {};
                d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                d.Width = reqInstBytes;
                d.Height = 1u;
                d.DepthOrArraySize = 1u;
                d.MipLevels = 1u;
                d.SampleDesc.Count = 1u;
                d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                resizeOk = SUCCEEDED(dev5->CreateCommittedResource(
                    &upHeap, D3D12_HEAP_FLAG_NONE, &d,
                    D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                    __uuidof(ID3D12Resource), reinterpret_cast<void**>(&newInstRes))) &&
                    newInstRes != nullptr;
                if (resizeOk)
                {
                    (void)newInstRes->SetName(L"Firedodo_DxrInstanceDescUpload");
                    resizeOk = (mapDxrUploadPersistent(newInstRes, newInstMapped) != nullptr);
                }
            }
            if (!resizeOk)
            {
                if (newInstRes)
                {
                    unmapDxrUploadPointer(newInstRes, newInstMapped);
                    newInstRes->Release();
                }
                if (newScratchRes) newScratchRes->Release();
                if (newTlasRes) newTlasRes->Release();
                rollbackPendingCompactions();
                mDXRActive = false;
                return false;
            }
            if (needGrowTlas)
            {
                void* oldTlas = mTLASBuffer;
                UINT64 oldTlasBytes = mTLASSize;
                mTLASBuffer = newTlasRes;
                mTLASSize = allocTlasBytes;
                publishDxrBridgeTlasAndRtVramBytes(
                    mTLASSize, mBLASSize, mRTReflectionSharedD3D12, mRTShadowSharedD3D12, mRTTexWidth, mRTTexHeight);
                (void)retireVoidD3D12ResourceFenceDeferredOrDrain(
                    oldTlas, oldTlasBytes,
                    mD3D12Device, mD3D12Queue,
                    mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                    mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                    mD3D12PresentCount, "dxr-tlas-grow");
            }
            if (needGrowScratch)
            {
                void* oldScratch = mScratchBuffer;
                UINT64 oldScratchBytes = sDxrTlasScratchCapBytes;
                mScratchBuffer = newScratchRes;
                sDxrTlasScratchCapBytes = allocScratchBytes;
                (void)retireVoidD3D12ResourceFenceDeferredOrDrain(
                    oldScratch, oldScratchBytes,
                    mD3D12Device, mD3D12Queue,
                    mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                    mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                    mD3D12PresentCount, "dxr-tlas-scratch-grow");
            }
            {
                void* oldInst = mInstanceDescBuffer;
                const UINT64 prevInstCapBytes = instRes ? instRes->GetDesc().Width : 0ULL;
                unmapDxrUploadPointer(reinterpret_cast<ID3D12Resource*>(oldInst), sDxrInstanceDescMapped);
                mInstanceDescBuffer = newInstRes;
                sDxrInstanceDescMapped = newInstMapped;
                (void)retireVoidD3D12ResourceFenceDeferredOrDrain(
                    oldInst,
                    prevInstCapBytes ? prevInstCapBytes
                                     : (static_cast<UINT64>(mInstanceCount) * sizeof(D3D12_RAYTRACING_INSTANCE_DESC) * 3ULL),
                    mD3D12Device, mD3D12Queue,
                    mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                    mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                    mD3D12PresentCount, "dxr-instdesc-grow");
            }
            mInstanceCount = neededTlasInstances;
            instRes = reinterpret_cast<ID3D12Resource*>(mInstanceDescBuffer);
            tlasRes = reinterpret_cast<ID3D12Resource*>(mTLASBuffer);
            scratchRes = reinterpret_cast<ID3D12Resource*>(mScratchBuffer);
            multiPartTlasGrew = true;
            invalidateDxrPerSliceUploadCaches();
        }
    }

    // 2. Monolithic baseVertex=0 GPU-skinned BLAS is intentionally disabled (Phase 15: riggedIbResource
    // contains per-submesh 0..N-1 indices without baseVertex offsets; keep StaticArena BLAS cleanly in TLAS).
    ID3D12Resource* activeSkinnedVb = (hasBindlessScene && dxrScene.skinnedVbResource)
        ? dxrScene.skinnedVbResource
        : nativeGBuf.skinnedVbRes;
    const std::uint32_t activeSkinnedVertCount = (hasBindlessScene && dxrScene.skinnedVbResource)
        ? dxrScene.skinnedVertexCount
        : nativeGBuf.skinnedVertexCount;
    ID3D12Resource* activeRiggedIb = hasBindlessScene ? dxrScene.riggedIbResource : nullptr;
    const std::uint32_t activeRiggedIdxCount = hasBindlessScene ? dxrScene.riggedIndexCount : 0u;
    std::uint32_t effRiggedIdxCount = 0u;
    const std::uint32_t dynamicSkinnedTriVerts = prepareDynamicSkinnedBLASResources(
        false,
        dev5,
        activeSkinnedVb,
        activeSkinnedVertCount,
        activeRiggedIb,
        activeRiggedIdxCount,
        mD3D12Device, mD3D12Queue,
        mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
        mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
        mD3D12PresentCount,
        &effRiggedIdxCount);
    const bool useDynamicSkinnedBlas =
        (dynamicSkinnedTriVerts >= 3u && sDynamicSkinnedBLASBuffer != nullptr);
    const D3D12_GPU_VIRTUAL_ADDRESS desiredSlot3BlasAddr = useDynamicSkinnedBlas
        ? sDynamicSkinnedBLASBuffer->GetGPUVirtualAddress()
        : blasRes->GetGPUVirtualAddress();
    const std::uint32_t desiredSlot3TriVerts = useDynamicSkinnedBlas ? dynamicSkinnedTriVerts : 0u;

    const bool hasRealSceneBlas = (useStaticArenaBlas || useDynamicSkinnedBlas || useSkinnedMultiPartBlas);
    // R78 (D7): Do not trace phantom bootstrap cubes/wall when no real scene BLAS exists.
    if (!hasRealSceneBlas)
    {
        rollbackPendingCompactions();
        sceneResourcesCpu.finish();
        mDXRActive = false;
        return false;
    }

    sceneResourcesCpu.finish();
    NativeSceneCpuPhaseScope allocatorCpu(cpuProbe, CpuPhase::DxrAllocatorAcquire);
    bool dxrUsedAuxAlloc = false;
    S32 dxrAllocSlotIdx = 0;
    bool dxrReusedAlloc = false;
    ID3D12CommandAllocator* alloc = acquireRtxPresentFrameCommandAllocator(
        mD3D12Allocators,
        mD3D12FrameSlot,
        mD3D12Fence,
        mD3D12FenceEvent,
        dxrUsedAuxAlloc,
        dxrAllocSlotIdx,
        dxrReusedAlloc,
        cpuProbe);
    allocatorCpu.finish();
    (void)dxrReusedAlloc;
    if (!alloc)
    {
        rollbackPendingCompactions();
        mDXRActive = false;
        return false;
    }

    NativeSceneCpuPhaseScope instanceUploadCpu(cpuProbe, CpuPhase::DxrInstanceUpload);
    // Dynamic refit / update of scene instances in TLAS using per-frame-in-flight instance descriptor slice
    sDXRInstanceSliceSlot = nextInstanceSlice;
    const UINT instanceSliceStride = (sizeof(D3D12_RAYTRACING_INSTANCE_DESC) * mInstanceCount + 255U) & ~255U;
    const size_t instanceSliceOffset = static_cast<size_t>(sDXRInstanceSliceSlot) * instanceSliceStride;
    const D3D12_GPU_VIRTUAL_ADDRESS fallbackBlasAddr = blasRes->GetGPUVirtualAddress();
    const bool useDxrInstCache = dxrInstanceCacheEnabled();

    if (useCombinedMultiPartTlas && useDxrInstCache)
    {
        auto& sl = sDxrInstSliceCache[sDXRInstanceSliceSlot];
        const UINT totalActiveCount = std::min<UINT>(
            mInstanceCount,
            static_cast<UINT>(activeStaticPartCount + activeSkinnedPartCount));
        const UINT clampedStaticCount = std::min<UINT>(mInstanceCount, static_cast<UINT>(activeStaticPartCount));
        const bool haveCachedStaticDescs =
            (sCachedMultiPartStaticSnap.snapshotEpoch != 0u) &&
            (sCachedMultiPartStaticSnap.packedStaticInstDescs.size() == activeStaticPartCount) &&
            (activeStaticPartCount > 0u) &&
            (reusedCachedStaticSnap || activeStaticPartsPtr == &staticParts);
        const std::uint64_t curStaticSnapEpoch = haveCachedStaticDescs ? sCachedMultiPartStaticSnap.snapshotEpoch : 0u;
        const std::uint64_t curStaticInstDescRev = haveCachedStaticDescs ? sCachedMultiPartStaticSnap.instDescRev : 0u;

        const bool sliceGeometryValid =
            sl.initializedFullSlice &&
            sl.instRes == instRes &&
            sl.instanceCount == mInstanceCount &&
            sl.fallbackBlasAddr == fallbackBlasAddr;
        const bool staticPrefixResident =
            sliceGeometryValid &&
            haveCachedStaticDescs &&
            curStaticSnapEpoch != 0u &&
            sl.staticSnapEpoch == curStaticSnapEpoch &&
            sl.staticInstDescRev == curStaticInstDescRev &&
            sl.staticPartCount == activeStaticPartCount;

        const UINT writeBegin = staticPrefixResident ? clampedStaticCount : 0u;
        const UINT writeEnd = sliceGeometryValid
            ? std::min<UINT>(mInstanceCount, std::max<UINT>(totalActiveCount, sl.maxWrittenActiveCount))
            : mInstanceCount;

        if (writeEnd > writeBegin)
        {
            static thread_local std::vector<D3D12_RAYTRACING_INSTANCE_DESC> sDxrInstStagingRam;
            const UINT writeCount = writeEnd - writeBegin;
            sDxrInstStagingRam.resize(writeCount);
            D3D12_RAYTRACING_INSTANCE_DESC* const ramDst = sDxrInstStagingRam.data();
            const LLVector3 camPos = pack.mCameraPosition;

            if (writeBegin < clampedStaticCount)
            {
                const UINT copyStatCount = std::min<UINT>(clampedStaticCount - writeBegin, writeCount);
                if (haveCachedStaticDescs)
                {
                    std::memcpy(
                        ramDst,
                        sCachedMultiPartStaticSnap.packedStaticInstDescs.data() + writeBegin,
                        static_cast<std::size_t>(copyStatCount) * sizeof(D3D12_RAYTRACING_INSTANCE_DESC));
                }
                else
                {
                    for (UINT j = 0u; j < copyStatCount; ++j)
                    {
                        const UINT i = writeBegin + j;
                        D3D12_RAYTRACING_INSTANCE_DESC desc = {};
                        const bool hasAlphaCut = (activeStaticParts[i].instanceMeta.uvScaleAndCutoff[2] > 0.0f);
                        const bool forceDistantFoliageOpaque =
                            hasAlphaCut &&
                            (extractStaticPartCamDistSq(activeStaticParts[i], camPos.mV[0], camPos.mV[1], camPos.mV[2]) > (72.0f * 72.0f));
                        std::memcpy(desc.Transform, activeStaticParts[i].worldTransform, sizeof(desc.Transform));
                        desc.InstanceID = i;
                        desc.InstanceMask = activeStaticParts[i].noShadowCaster
                            ? 0x01u
                            : (activeStaticParts[i].noLocalLightShadowCaster ? 0x03u : 0x07u);
                        const std::size_t ci = activeStaticCacheIndices[i];
                        const MultiPartStaticBlasEntry* entryPtr =
                            (ci < sMultiPartStaticBlasCache.size()) ? &sMultiPartStaticBlasCache[ci] : nullptr;
                        desc.Flags = computeDxrStaticInstanceFlags(
                            activeStaticParts[i], entryPtr, forceDistantFoliageOpaque, ommEnabledThisFrame);
                        desc.AccelerationStructure = multiPartBlasAddrs[i];
                        ramDst[j] = desc;
                    }
                }
            }

            const UINT skinBeg = std::max<UINT>(writeBegin, clampedStaticCount);
            const UINT skinEnd = std::min<UINT>(writeEnd, totalActiveCount);
            for (UINT i = skinBeg; i < skinEnd; ++i)
            {
                const std::size_t si = static_cast<std::size_t>(i - clampedStaticCount);
                D3D12_RAYTRACING_INSTANCE_DESC desc = {};
                // R78 (D8): Allow alpha-cutout across all active skinned parts (up to 128), not just the first 32.
                const bool hasAlphaCut = (skinnedParts[si].instanceMeta.uvScaleAndCutoff[2] > 0.0f);
                std::memcpy(desc.Transform, skinnedParts[si].worldTransform, sizeof(desc.Transform));
                desc.InstanceID = i;
                desc.InstanceMask = skinnedParts[si].noShadowCaster ? 0x01u : 0x07u;
                desc.Flags = D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_CULL_DISABLE |
                    (hasAlphaCut ? D3D12_RAYTRACING_INSTANCE_FLAG_FORCE_NON_OPAQUE
                                 : D3D12_RAYTRACING_INSTANCE_FLAG_FORCE_OPAQUE);
                desc.AccelerationStructure = curSkinnedBlasAddrs[si];
                ramDst[i - writeBegin] = desc;
            }

            const UINT emptyBeg = std::max<UINT>(writeBegin, totalActiveCount);
            for (UINT i = emptyBeg; i < writeEnd; ++i)
            {
                D3D12_RAYTRACING_INSTANCE_DESC desc = {};
                desc.Transform[0][0] = 1.0f;
                desc.Transform[1][1] = 1.0f;
                desc.Transform[2][2] = 1.0f;
                desc.InstanceID = i;
                desc.InstanceMask = 0x00u;
                desc.AccelerationStructure = fallbackBlasAddr;
                ramDst[i - writeBegin] = desc;
            }

            uint8_t* pInstBytes = mapDxrUploadPersistent(instRes, sDxrInstanceDescMapped);
            if (pInstBytes)
            {
                const size_t subByteOff =
                    instanceSliceOffset + static_cast<size_t>(writeBegin) * sizeof(D3D12_RAYTRACING_INSTANCE_DESC);
                const size_t subByteLen =
                    static_cast<size_t>(writeCount) * sizeof(D3D12_RAYTRACING_INSTANCE_DESC);
                std::memcpy(pInstBytes + subByteOff, ramDst, subByteLen);
                sl.instRes = instRes;
                sl.instanceCount = mInstanceCount;
                sl.staticSnapEpoch = curStaticSnapEpoch;
                sl.staticInstDescRev = curStaticInstDescRev;
                sl.staticPartCount = activeStaticPartCount;
                sl.maxWrittenActiveCount = totalActiveCount;
                sl.fallbackBlasAddr = fallbackBlasAddr;
                sl.initializedFullSlice = true;
            }
            else
            {
                sl = {};
            }
        }
        else
        {
            sl.maxWrittenActiveCount = totalActiveCount;
        }
    }
    else
    {
        sDxrInstSliceCache[sDXRInstanceSliceSlot] = {};
        uint8_t* pInstBytes = mapDxrUploadPersistent(instRes, sDxrInstanceDescMapped);
        if (pInstBytes)
        {
            D3D12_RAYTRACING_INSTANCE_DESC* pInstData = reinterpret_cast<D3D12_RAYTRACING_INSTANCE_DESC*>(
                pInstBytes + instanceSliceOffset);
            const LLVector3 camPos = pack.mCameraPosition;
            const LLVector3 fwd = pack.mCameraForward;

            // Slot 0..N-1: Multi-part StaticArena + GPU-skinned slice BLASes, single StaticArena BLAS, or procedural fallback cubes
            if (useCombinedMultiPartTlas)
            {
                for (UINT i = 0u; i < mInstanceCount; ++i)
                {
                    pInstData[i] = {};
                    if (i < activeStaticPartCount)
                    {
                        const bool hasAlphaCut = (activeStaticParts[i].instanceMeta.uvScaleAndCutoff[2] > 0.0f);
                        const bool forceDistantFoliageOpaque =
                            hasAlphaCut &&
                            (extractStaticPartCamDistSq(activeStaticParts[i], camPos.mV[0], camPos.mV[1], camPos.mV[2]) > (72.0f * 72.0f));
                        std::memcpy(pInstData[i].Transform, activeStaticParts[i].worldTransform, sizeof(pInstData[i].Transform));
                        pInstData[i].InstanceID = i;
                        pInstData[i].InstanceMask = activeStaticParts[i].noShadowCaster
                            ? 0x01u
                            : (activeStaticParts[i].noLocalLightShadowCaster ? 0x03u : 0x07u);
                        const std::size_t ci = activeStaticCacheIndices[i];
                        const MultiPartStaticBlasEntry* entryPtr =
                            (ci < sMultiPartStaticBlasCache.size()) ? &sMultiPartStaticBlasCache[ci] : nullptr;
                        pInstData[i].Flags = computeDxrStaticInstanceFlags(
                            activeStaticParts[i], entryPtr, forceDistantFoliageOpaque, ommEnabledThisFrame);
                        pInstData[i].AccelerationStructure = multiPartBlasAddrs[i];
                    }
                    else if (i < activeStaticPartCount + activeSkinnedPartCount)
                    {
                        const std::size_t si = static_cast<std::size_t>(i) - activeStaticPartCount;
                        // R78 (D8): Allow alpha-cutout across all active skinned parts (up to 128), not just the first 32.
                        const bool hasAlphaCut = (skinnedParts[si].instanceMeta.uvScaleAndCutoff[2] > 0.0f);
                        std::memcpy(pInstData[i].Transform, skinnedParts[si].worldTransform, sizeof(pInstData[i].Transform));
                        pInstData[i].InstanceID = i;
                        pInstData[i].InstanceMask = skinnedParts[si].noShadowCaster ? 0x01u : 0x07u;
                        pInstData[i].Flags = D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_CULL_DISABLE |
                            (hasAlphaCut ? D3D12_RAYTRACING_INSTANCE_FLAG_FORCE_NON_OPAQUE
                                         : D3D12_RAYTRACING_INSTANCE_FLAG_FORCE_OPAQUE);
                        pInstData[i].AccelerationStructure = curSkinnedBlasAddrs[si];
                    }
                    else
                    {
                        pInstData[i].Transform[0][0] = 1.0f;
                        pInstData[i].Transform[1][1] = 1.0f;
                        pInstData[i].Transform[2][2] = 1.0f;
                        pInstData[i].InstanceID = i;
                        pInstData[i].InstanceMask = 0x00u;
                        pInstData[i].AccelerationStructure = fallbackBlasAddr;
                    }
                }
            }
            else
            {
                pInstData[0] = {};
                if (useStaticArenaBlas)
                {
                    std::memcpy(pInstData[0].Transform, dxrScene.staticWorldTransform, sizeof(dxrScene.staticWorldTransform));
                    pInstData[0].InstanceID = 0u;
                    pInstData[0].InstanceMask = 0xFFu;
                    pInstData[0].Flags = D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_CULL_DISABLE |
                        D3D12_RAYTRACING_INSTANCE_FLAG_FORCE_NON_OPAQUE;
                    pInstData[0].AccelerationStructure = desiredSlot0BlasAddr;
                }
                else
                {
                    pInstData[0].Transform[0][0] = 32.0f;
                    pInstData[0].Transform[1][1] = 0.05f;
                    pInstData[0].Transform[2][2] = 32.0f;
                    pInstData[0].Transform[0][3] = camPos.mV[0];
                    pInstData[0].Transform[1][3] = camPos.mV[1] - 1.5f;
                    pInstData[0].Transform[2][3] = camPos.mV[2];
                    pInstData[0].InstanceID = 0u;
                    pInstData[0].InstanceMask = hasRealSceneBlas ? 0x00u : 0xFFu;
                    pInstData[0].Flags = D3D12_RAYTRACING_INSTANCE_FLAG_NONE;
                    pInstData[0].AccelerationStructure = fallbackBlasAddr;
                }

                // Slots 1..2: Masked out (0x00) whenever real scene BLAS geometry is active so procedural
                // cubes never cast phantom shadows/reflections in front of the viewer camera.
                if (mInstanceCount > 1u)
                {
                    pInstData[1] = {};
                    pInstData[1].Transform[0][0] = 1.0f;
                    pInstData[1].Transform[1][1] = 1.0f;
                    pInstData[1].Transform[2][2] = 1.0f;
                    pInstData[1].Transform[0][3] = camPos.mV[0] + fwd.mV[0] * 2.5f;
                    pInstData[1].Transform[1][3] = camPos.mV[1] + fwd.mV[1] * 2.5f;
                    pInstData[1].Transform[2][3] = camPos.mV[2] + fwd.mV[2] * 2.5f;
                    pInstData[1].InstanceID = 1u;
                    pInstData[1].InstanceMask = hasRealSceneBlas ? 0x00u : 0xFFu;
                    pInstData[1].AccelerationStructure = fallbackBlasAddr;
                }
                if (mInstanceCount > 2u)
                {
                    pInstData[2] = {};
                    pInstData[2].Transform[0][0] = 1.0f;
                    pInstData[2].Transform[1][1] = 1.0f;
                    pInstData[2].Transform[2][2] = 1.0f;
                    pInstData[2].Transform[1][3] = 1.0f;
                    pInstData[2].InstanceID = 2u;
                    pInstData[2].InstanceMask = hasRealSceneBlas ? 0x00u : 0xFFu;
                    pInstData[2].AccelerationStructure = fallbackBlasAddr;
                }
                if (mInstanceCount > 3u)
                {
                    pInstData[3] = {};
                    pInstData[3].Transform[0][0] = 1.0f;
                    pInstData[3].Transform[1][1] = 1.0f;
                    pInstData[3].Transform[2][2] = 1.0f;
                    pInstData[3].Transform[0][3] = 0.0f;
                    pInstData[3].Transform[1][3] = useDynamicSkinnedBlas ? 0.0f : 1.0f;
                    pInstData[3].Transform[2][3] = 0.0f;
                    pInstData[3].InstanceID = (hasBindlessScene && dxrScene.instanceCount == 2u) ? 1u : 3u;
                    pInstData[3].InstanceMask = useDynamicSkinnedBlas
                        ? 0xFFu
                        : (hasRealSceneBlas ? 0x00u : 0xFFu);
                    pInstData[3].InstanceContributionToHitGroupIndex = 0u;
                    pInstData[3].Flags = useDynamicSkinnedBlas
                        ? D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_CULL_DISABLE
                        : D3D12_RAYTRACING_INSTANCE_FLAG_NONE;
                    pInstData[3].AccelerationStructure = desiredSlot3BlasAddr;
                }
                for (UINT i = 4u; i < mInstanceCount; ++i)
                {
                    pInstData[i] = {};
                    pInstData[i].Transform[0][0] = 1.0f;
                    pInstData[i].Transform[1][1] = 1.0f;
                    pInstData[i].Transform[2][2] = 1.0f;
                    pInstData[i].InstanceID = i;
                    pInstData[i].InstanceMask = 0x00u;
                    pInstData[i].AccelerationStructure = fallbackBlasAddr;
                }
            }
        }
    }

    instanceUploadCpu.finish();
    NativeSceneCpuPhaseScope commandListSetupCpu(cpuProbe, CpuPhase::DxrCommandListSetup);
    ID3D12Resource* activeDepthRes = (hasBindlessScene && dxrScene.depthResource)
        ? dxrScene.depthResource
        : nativeGBuf.depthRes;
    ID3D12Resource* activeThinGBufRes = (hasBindlessScene && dxrScene.normalRoughnessResource)
        ? dxrScene.normalRoughnessResource
        : nativeGBuf.normalRoughnessRes;
    ID3D12Resource* activeVelocityRes = (hasBindlessScene && dxrScene.velocityResource)
        ? dxrScene.velocityResource
        : nullptr;
    const bool bindlessDispatchEligible =
        hasBindlessScene &&
        dxrScene.srvHeap != nullptr &&
        dxrScene.samplerHeap != nullptr &&
        activeDepthRes != nullptr &&
        activeThinGBufRes != nullptr &&
        ensureDxrBindlessComputePipeline(dev5);

    const U32 dxrSlot = static_cast<U32>(sDXRInstanceSliceSlot);
    bool useAsyncCompute =
        dxrAsyncComputeQueueEnabled() &&
        bindlessDispatchEligible &&
        (directQueue != nullptr) &&
        (bridgeFence != nullptr) &&
        sAsyncDxrCompute.ensureReady(dev5, dxrSlot) &&
        (sAsyncDxrCompute.fenceValue < UINT64_MAX - 1u);

    ID3D12GraphicsCommandList4* cmdList4 = directCmdList4;
    if (useAsyncCompute)
    {
        if (SUCCEEDED(sAsyncDxrCompute.cmdList4->Reset(sAsyncDxrCompute.allocators[dxrSlot], nullptr)))
        {
            sAsyncDxrCompute.cmdListOpen = true;
            cmdList4 = sAsyncDxrCompute.cmdList4;
        }
        else
        {
            useAsyncCompute = false;
            cmdList4 = directCmdList4;
        }
    }
    if (!useAsyncCompute)
    {
        if (FAILED(directCmdList4->Reset(alloc, nullptr)))
        {
            rollbackPendingCompactions();
            mDXRActive = false;
            return false;
        }
    }

    (void)sDxrGpuTimestampRing.ensureReady(dev5);
    sDxrGpuTimestampRing.harvestCompleted();
    const bool dxrTsCanRecord = sDxrGpuTimestampRing.canRecordSlot(dxrSlot);
    const U32 dxrTsBase = dxrSlot * DxrGpuTimestampRing::kQueriesPerSlot;
    bool dxrTsRecordedTrace = false;
    bool dxrTsRecordedRestir = false;
    if (dxrTsCanRecord)
    {
        cmdList4->EndQuery(sDxrGpuTimestampRing.queryHeap, D3D12_QUERY_TYPE_TIMESTAMP, dxrTsBase + 0u);
    }

    commandListSetupCpu.finish();
    NativeSceneCpuPhaseScope accelerationCpu(cpuProbe, CpuPhase::DxrAccelerationRecord);
    const firedodo_dxr_static::GeometryKey staticCandidate{
        dxrScene.staticVbResource, dxrScene.staticIbResource, staticVerts, staticIndices,
        staticRange.contentRevision, staticRange.firstIndex, staticRange.baseVertex};
    const bool needsStaticBuild = (isMultiPartStatic && useStaticArenaBlas)
        ? anyMultiPartNeedsBuild
        : (useStaticArenaBlas && !sStaticArenaBlasHistory.reusable(staticCandidate));
    std::uint32_t blasBuildsRecordedThisCmd = 0u;
    bool anyMultiPartBlasRecordedThisCmd = false;
    UINT64 sharedScratchCursor = 0ULL;
    const UINT64 sharedScratchCap = sStaticArenaScratchCapacity;
    const D3D12_GPU_VIRTUAL_ADDRESS sharedScratchBaseVa =
        sStaticArenaScratchBuffer ? sStaticArenaScratchBuffer->GetGPUVirtualAddress() : 0ULL;
    auto suballocateSharedScratchVa = [&](UINT64 reqBytes) noexcept -> D3D12_GPU_VIRTUAL_ADDRESS
    {
        const UINT64 alignedReq = std::max<UINT64>(256ULL, (reqBytes + 255ULL) & ~255ULL);
        if (sharedScratchCursor > 0ULL && sharedScratchCursor + alignedReq > sharedScratchCap)
        {
            D3D12_RESOURCE_BARRIER wrapBarrier = {};
            wrapBarrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
            wrapBarrier.UAV.pResource = sStaticArenaScratchBuffer;
            cmdList4->ResourceBarrier(1u, &wrapBarrier);
            sharedScratchCursor = 0ULL;
        }
        const D3D12_GPU_VIRTUAL_ADDRESS va = sharedScratchBaseVa + sharedScratchCursor;
        sharedScratchCursor += std::min(alignedReq, sharedScratchCap);
        return va;
    };

    static thread_local std::vector<ID3D12Resource*> sScopedBlasUavResources;
    static thread_local std::vector<D3D12_RESOURCE_BARRIER> sScopedBlasUavBarriers;
    static thread_local std::vector<D3D12_GPU_VIRTUAL_ADDRESS> sPostbuildEmitVas;
    static thread_local std::vector<std::size_t> sPostbuildEmitCacheIndices;
    static thread_local std::vector<DxrBlasCompactionRing::EmitItem> sPostbuildEmitItems;
    sScopedBlasUavResources.clear();
    sPostbuildEmitVas.clear();
    sPostbuildEmitCacheIndices.clear();
    sPostbuildEmitItems.clear();
    auto resolveBlasAllocRes = [](const auto& pool, const DxrBlasAllocation& a) noexcept -> ID3D12Resource*
    {
        if (a.dedicatedRes) return a.dedicatedRes;
        if (a.slabIdx < pool.slabs.size()) return pool.slabs[a.slabIdx].resource;
        return nullptr;
    };
    auto recordScopedBlasUavRes = [&](ID3D12Resource* res)
    {
        if (!res) return;
        for (ID3D12Resource* existing : sScopedBlasUavResources)
        {
            if (existing == res) return;
        }
        sScopedBlasUavResources.push_back(res);
    };
    const bool canEmitCompactionPostbuildThisSlot =
        (dxrSlot < DxrBlasCompactionRing::kSlotCount) &&
        !sDxrCompactionRing.slots[dxrSlot].pendingHarvest;

    if (isMultiPartStatic && useStaticArenaBlas)
    {
        if (!reusedCachedStaticSnap && anyMultiPartNeedsBuild)
        {
            static thread_local std::vector<std::uint8_t> sBuiltThisCmd;
            sBuiltThisCmd.assign(sMultiPartStaticBlasCache.size(), 0u);

            // Wildfire R157 (Path Tracing Steg 3A): Bake 4-state Opacity Micromaps on GPU and build their
            // OMM Arrays BEFORE constructing any OMM-linked static alpha-cutout BLASes.
#if defined(D3D12_RAYTRACING_OPACITY_MICROMAP_ARRAY_BYTE_ALIGNMENT)
            struct PendingOmmBakeJob
            {
                std::size_t partIdx = 0u;
                std::size_t cacheIdx = 0u;
                std::uint32_t triCount = 0u;
                UINT64 rawByteOffset = 0u;
                std::uint32_t descItemOffset = 0u;
            };
            static thread_local std::vector<PendingOmmBakeJob> sPendingOmmJobs;
            static thread_local std::vector<std::uint8_t> sOmmQueuedThisCmd;
            static thread_local std::vector<ID3D12Resource*> sOmmSlabUavResources;
            sPendingOmmJobs.clear();
            sOmmQueuedThisCmd.assign(sMultiPartStaticBlasCache.size(), 0u);
            sOmmSlabUavResources.clear();
            UINT64 totalOmmRawBytes = 0u;
            std::uint32_t totalOmmDescItems = 0u;
            const bool canBakeOmmOnCmd =
                hasBindlessScene &&
                dxrScene.srvHeap != nullptr &&
                dxrScene.samplerHeap != nullptr &&
                sDxrOmmBakeRootSig != nullptr &&
                sDxrOmmBakePso != nullptr &&
                activeStaticVb != nullptr &&
                activeStaticIb != nullptr &&
                dxrSlot < 3u;
            for (std::size_t pi = 0u; pi < activeStaticParts.size(); ++pi)
            {
                const std::size_t cacheIdx = activeStaticCacheIndices[pi];
                auto& cacheEntry = sMultiPartStaticBlasCache[cacheIdx];
                if (cacheEntry.built || !cacheEntry.hasOmm || cacheEntry.ommBuilt ||
                    !cacheEntry.ommAlloc.valid() || cacheEntry.ommTriCount == 0u ||
                    sOmmQueuedThisCmd[cacheIdx])
                {
                    continue;
                }
                sOmmQueuedThisCmd[cacheIdx] = 1u;
                if (!canBakeOmmOnCmd)
                {
                    cacheEntry.hasOmm = false;
                    continue;
                }
                const UINT64 bytesPerTri = (cacheEntry.ommSubdivLevel == 2u) ? 4ULL : 16ULL;
                const UINT64 jobRawBytes =
                    ((static_cast<UINT64>(cacheEntry.ommTriCount) * bytesPerTri) + 127ULL) & ~127ULL;
                sPendingOmmJobs.push_back(PendingOmmBakeJob{
                    pi, cacheIdx, cacheEntry.ommTriCount, totalOmmRawBytes, totalOmmDescItems});
                totalOmmRawBytes += jobRawBytes;
                totalOmmDescItems += cacheEntry.ommTriCount;
            }
            if (!sPendingOmmJobs.empty())
            {
                const UINT64 totalOmmDescBytes = static_cast<UINT64>(totalOmmDescItems) * 8ULL;
                const bool stagingOk = ensureDxrOmmBakeStagingSlice(
                    dev5, dxrSlot, totalOmmRawBytes, totalOmmDescBytes,
                    mD3D12Device, mD3D12Queue,
                    mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                    mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                    mD3D12PresentCount);
                if (stagingOk && sDxrOmmBakeStagingRaw[dxrSlot] && sDxrOmmBakeStagingDescs[dxrSlot])
                {
                    ID3D12Resource* rawStaging = sDxrOmmBakeStagingRaw[dxrSlot];
                    ID3D12Resource* descStaging = sDxrOmmBakeStagingDescs[dxrSlot];
                    D3D12_RESOURCE_BARRIER toUav[2] = {};
                    toUav[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    toUav[0].Transition = { rawStaging, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS };
                    toUav[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    toUav[1].Transition = { descStaging, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS };
                    cmdList4->ResourceBarrier(2u, toUav);

                    ID3D12DescriptorHeap* ommHeaps[2] = { dxrScene.srvHeap, dxrScene.samplerHeap };
                    cmdList4->SetDescriptorHeaps(2u, ommHeaps);
                    cmdList4->SetComputeRootSignature(sDxrOmmBakeRootSig);
                    cmdList4->SetPipelineState(sDxrOmmBakePso);
                    cmdList4->SetComputeRootShaderResourceView(1u, activeStaticVb->GetGPUVirtualAddress());
                    cmdList4->SetComputeRootShaderResourceView(2u, activeStaticIb->GetGPUVirtualAddress());
                    cmdList4->SetComputeRootUnorderedAccessView(3u, rawStaging->GetGPUVirtualAddress());
                    cmdList4->SetComputeRootUnorderedAccessView(4u, descStaging->GetGPUVirtualAddress());

                    for (const PendingOmmBakeJob& job : sPendingOmmJobs)
                    {
                        const auto& sp = activeStaticParts[job.partIdx];
                        const auto& m = sp.instanceMeta;
                        const bool useUvScale = ((m.materialFlags & 2048u) != 0u) &&
                            (std::fabs(m.uvScaleAndCutoff[0]) + std::fabs(m.uvScaleAndCutoff[1]) > 1e-8f);
                        const float effScaleX = useUvScale ? m.uvScaleAndCutoff[0] : 1.0f;
                        const float effScaleY = useUvScale ? m.uvScaleAndCutoff[1] : 1.0f;
                        const float effCutoff = std::max(m.uvScaleAndCutoff[2], 0.001f);
                        const float effBaseAlpha = std::clamp(m.baseColor[3], 0.0f, 1.0f);
                        struct OmmPush12
                        {
                            uint32_t srvBase;
                            uint32_t texSlot;
                            uint32_t samplerAndFlags;
                            uint32_t firstIndex;
                            int32_t  baseVertex;
                            uint32_t triCount;
                            uint32_t rawOffBytes;
                            uint32_t descOffItems;
                            float    uvScaleX;
                            float    uvScaleY;
                            float    cutoff;
                            float    baseAlpha;
                        } push{};
                        const auto& ce = sMultiPartStaticBlasCache[job.cacheIdx];
                        const uint32_t subdivLevel = (ce.ommSubdivLevel == 2u) ? 2u : 3u;
                        push.srvBase = dxrScene.srvFrameDescriptorBase;
                        push.texSlot = m.baseColorHeapIdx;
                        push.samplerAndFlags = (m.samplerHeapIdx & 7u) |
                            (((m.materialFlags & 65536u) != 0u) ? 8u : 0u) |
                            ((subdivLevel & 0xFu) << 4u);
                        push.firstIndex = sp.range.firstIndex;
                        push.baseVertex = sp.range.baseVertex;
                        push.triCount = job.triCount;
                        push.rawOffBytes = static_cast<uint32_t>(job.rawByteOffset);
                        push.descOffItems = job.descItemOffset;
                        push.uvScaleX = effScaleX;
                        push.uvScaleY = effScaleY;
                        push.cutoff = effCutoff;
                        push.baseAlpha = effBaseAlpha;
                        cmdList4->SetComputeRoot32BitConstants(0u, 12u, &push, 0u);
                        cmdList4->Dispatch(job.triCount, 1u, 1u);
                    }

                    D3D12_RESOURCE_BARRIER toSrv[2] = {};
                    toSrv[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    toSrv[0].Transition = { rawStaging, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE };
                    toSrv[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    toSrv[1].Transition = { descStaging, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE };
                    cmdList4->ResourceBarrier(2u, toSrv);

                    const D3D12_GPU_VIRTUAL_ADDRESS rawBaseVa = rawStaging->GetGPUVirtualAddress();
                    const D3D12_GPU_VIRTUAL_ADDRESS descBaseVa = descStaging->GetGPUVirtualAddress();
                    for (const PendingOmmBakeJob& job : sPendingOmmJobs)
                    {
                        auto& cacheEntry = sMultiPartStaticBlasCache[job.cacheIdx];
                        D3D12_RAYTRACING_OPACITY_MICROMAP_HISTOGRAM_ENTRY hist = {};
                        hist.Count = job.triCount;
                        hist.SubdivisionLevel = (cacheEntry.ommSubdivLevel == 2u) ? 2u : 3u;
                        hist.Format = D3D12_RAYTRACING_OPACITY_MICROMAP_FORMAT_OC1_4_STATE;

                        D3D12_RAYTRACING_OPACITY_MICROMAP_ARRAY_DESC arrDesc = {};
                        arrDesc.NumOmmHistogramEntries = 1u;
                        arrDesc.pOmmHistogram = &hist;
                        arrDesc.InputBuffer = rawBaseVa + job.rawByteOffset;
                        arrDesc.PerOmmDescs.StartAddress = descBaseVa + static_cast<UINT64>(job.descItemOffset) * 8ULL;
                        arrDesc.PerOmmDescs.StrideInBytes = 8ULL;

                        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC ommBd = {};
                        ommBd.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_OPACITY_MICROMAP_ARRAY;
                        ommBd.Inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
                        ommBd.Inputs.NumDescs = 1u;
                        ommBd.Inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
                        ommBd.Inputs.pOpacityMicromapArrayDesc = &arrDesc;
                        ommBd.DestAccelerationStructureData = cacheEntry.ommAlloc.gpuVa;
                        ommBd.ScratchAccelerationStructureData = suballocateSharedScratchVa(cacheEntry.ommScratchCap);
                        cmdList4->BuildRaytracingAccelerationStructure(&ommBd, 0u, nullptr);

                        ID3D12Resource* ommSlabRes = resolveBlasAllocRes(sStaticOmmSlabPool, cacheEntry.ommAlloc);
                        if (ommSlabRes)
                        {
                            bool foundRes = false;
                            for (ID3D12Resource* r : sOmmSlabUavResources)
                            {
                                if (r == ommSlabRes) { foundRes = true; break; }
                            }
                            if (!foundRes) sOmmSlabUavResources.push_back(ommSlabRes);
                        }
                    }

                    static thread_local std::vector<D3D12_RESOURCE_BARRIER> sOmmPostBarriers;
                    sOmmPostBarriers.clear();
                    for (ID3D12Resource* ommRes : sOmmSlabUavResources)
                    {
                        D3D12_RESOURCE_BARRIER ub = {};
                        ub.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                        ub.UAV.pResource = ommRes;
                        sOmmPostBarriers.push_back(ub);
                    }
                    D3D12_RESOURCE_BARRIER toCommon[2] = {};
                    toCommon[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    toCommon[0].Transition = { rawStaging, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON };
                    toCommon[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    toCommon[1].Transition = { descStaging, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON };
                    sOmmPostBarriers.push_back(toCommon[0]);
                    sOmmPostBarriers.push_back(toCommon[1]);
                    cmdList4->ResourceBarrier(static_cast<UINT>(sOmmPostBarriers.size()), sOmmPostBarriers.data());
                }
                else
                {
                    for (const PendingOmmBakeJob& job : sPendingOmmJobs)
                    {
                        sMultiPartStaticBlasCache[job.cacheIdx].hasOmm = false;
                    }
                }
            }
#endif

            for (std::size_t pi = 0u; pi < activeStaticParts.size(); ++pi)
            {
                const std::size_t cacheIdx = activeStaticCacheIndices[pi];
                auto& cacheEntry = sMultiPartStaticBlasCache[cacheIdx];
                if (cacheEntry.built || sBuiltThisCmd[cacheIdx])
                {
                    continue;
                }
                sBuiltThisCmd[cacheIdx] = 1u;
                ++blasBuildsRecordedThisCmd;
                anyMultiPartBlasRecordedThisCmd = true;
                auto geomDesc = describeStaticArenaTriangles(
                    *activeStaticVb, *activeStaticIb, activeStaticParts[pi].range);
                D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS blasInputs = {};
                blasInputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
                blasInputs.Flags =
                    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE |
                    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_COMPACTION;
#if defined(D3D12_RAYTRACING_OPACITY_MICROMAP_ARRAY_BYTE_ALIGNMENT)
                D3D12_RAYTRACING_GEOMETRY_TRIANGLES_DESC ommBaseTri = geomDesc.Triangles;
                D3D12_RAYTRACING_GEOMETRY_OMM_LINKAGE_DESC ommLink = {};
                if (cacheEntry.hasOmm && cacheEntry.ommAlloc.valid())
                {
                    ommLink.OpacityMicromapIndexBuffer = { 0ULL, 0ULL };
                    ommLink.OpacityMicromapIndexFormat = DXGI_FORMAT_UNKNOWN;
                    ommLink.OpacityMicromapBaseLocation = 0u;
                    ommLink.OpacityMicromapArray = cacheEntry.ommAlloc.gpuVa;
                    geomDesc.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_OMM_TRIANGLES;
                    geomDesc.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_NONE;
                    geomDesc.OmmTriangles.pTriangles = &ommBaseTri;
                    geomDesc.OmmTriangles.pOmmLinkage = &ommLink;
                    blasInputs.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_DISABLE_OMMS;
                }
#endif
                blasInputs.NumDescs = 1u;
                blasInputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
                blasInputs.pGeometryDescs = &geomDesc;

                D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC buildDesc = {};
                buildDesc.Inputs = blasInputs;
                buildDesc.DestAccelerationStructureData = cacheEntry.alloc.gpuVa;
                buildDesc.ScratchAccelerationStructureData = suballocateSharedScratchVa(cacheEntry.scratchCap);
                cmdList4->BuildRaytracingAccelerationStructure(&buildDesc, 0u, nullptr);
                cacheEntry.builtDxrFrame = curDxrSubmitSerial;
                recordScopedBlasUavRes(resolveBlasAllocRes(sStaticBlasSlabPool, cacheEntry.alloc));
                if (canEmitCompactionPostbuildThisSlot &&
                    cacheEntry.compactionState == StaticBlasCompactionState::None &&
                    sPostbuildEmitVas.size() < DxrBlasCompactionRing::kMaxQueriesPerSlot)
                {
                    sPostbuildEmitVas.push_back(cacheEntry.alloc.gpuVa);
                    sPostbuildEmitCacheIndices.push_back(cacheIdx);
                    sPostbuildEmitItems.push_back(DxrBlasCompactionRing::EmitItem{
                        cacheEntry.key, cacheEntry.alloc.gpuVa, cacheEntry.alloc.byteSize });
                }
            }
        }
        for (const auto& comp : pendingCompactions)
        {
            cmdList4->CopyRaytracingAccelerationStructure(
                comp.dstGpuVa,
                comp.srcGpuVa,
                D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE_COMPACT);
            recordScopedBlasUavRes(resolveBlasAllocRes(sStaticBlasSlabPool, comp.newAlloc));
            ++blasBuildsRecordedThisCmd;
            anyMultiPartBlasRecordedThisCmd = true;
        }
    }
    else if (useStaticArenaBlas && !recordStaticArenaBLASBuildIfNeeded(
            cmdList4, dxrScene.staticVbResource, dxrScene.staticIbResource,
            staticRange, staticCandidate))
    {
        (void)cmdList4->Close();
        if (useAsyncCompute)
        {
            sAsyncDxrCompute.cmdListOpen = false;
        }
        rollbackPendingCompactions();
        mDXRActive = false;
        return false;
    }

    const bool needRiggedIbTransition =
        (useSkinnedMultiPartBlas && queriedRiggedIb && queriedRiggedIb != activeStaticIb);
    bool riggedIbTransitionedForDxr = false;
    if (!useAsyncCompute && needRiggedIbTransition)
    {
        D3D12_RESOURCE_BARRIER riggedIbToSrv = {};
        riggedIbToSrv.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        riggedIbToSrv.Transition.pResource = queriedRiggedIb;
        riggedIbToSrv.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        riggedIbToSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_INDEX_BUFFER;
        riggedIbToSrv.Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        cmdList4->ResourceBarrier(1u, &riggedIbToSrv);
        riggedIbTransitionedForDxr = true;
    }
    if (useSkinnedMultiPartBlas)
    {
        for (std::size_t si = 0u; si < skinnedParts.size(); ++si)
        {
            const SkinnedBlasOp op = skinnedBlasOps[si];
            if (op == SkinnedBlasOp::None)
            {
                continue;
            }
            auto& cacheEntry = sDynamicSkinnedSliceBlasCache[skinnedCacheIndices[si]];
            const auto geomDesc = describeDxrTrianglesWithStride(
                *queriedSkinnedVb, *queriedRiggedIb, kNativeSkinnedVertexStrideBytes, skinnedParts[si].range);
            D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS blasInputs = {};
            blasInputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
            blasInputs.Flags =
                D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE |
                D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD;
            if (op == SkinnedBlasOp::Refit)
            {
                blasInputs.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE;
            }
            blasInputs.NumDescs = 1u;
            blasInputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
            blasInputs.pGeometryDescs = &geomDesc;

            D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC buildDesc = {};
            buildDesc.Inputs = blasInputs;
            buildDesc.SourceAccelerationStructureData =
                (op == SkinnedBlasOp::Refit) ? cacheEntry.alloc.gpuVa : 0ULL;
            buildDesc.DestAccelerationStructureData = cacheEntry.alloc.gpuVa;
            buildDesc.ScratchAccelerationStructureData = suballocateSharedScratchVa(cacheEntry.scratchCap);
            cmdList4->BuildRaytracingAccelerationStructure(&buildDesc, 0u, nullptr);
            recordScopedBlasUavRes(resolveBlasAllocRes(sSkinnedBlasSlabPool, cacheEntry.alloc));
            ++blasBuildsRecordedThisCmd;
            anyMultiPartBlasRecordedThisCmd = true;
        }
    }
    if (!sScopedBlasUavResources.empty())
    {
        sScopedBlasUavBarriers.resize(sScopedBlasUavResources.size());
        for (std::size_t ri = 0u; ri < sScopedBlasUavResources.size(); ++ri)
        {
            sScopedBlasUavBarriers[ri] = {};
            sScopedBlasUavBarriers[ri].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
            sScopedBlasUavBarriers[ri].UAV.pResource = sScopedBlasUavResources[ri];
        }
        cmdList4->ResourceBarrier(
            static_cast<UINT>(sScopedBlasUavBarriers.size()),
            sScopedBlasUavBarriers.data());
    }
    bool compactionPostbuildRecorded = false;
    if (canEmitCompactionPostbuildThisSlot &&
        !sPostbuildEmitVas.empty() &&
        sDxrCompactionRing.ensureSlotResources(dev5, dxrSlot))
    {
        auto& ringSlot = sDxrCompactionRing.slots[dxrSlot];
        ringSlot.items = sPostbuildEmitItems;
        for (std::size_t ii = 0u; ii < sPostbuildEmitCacheIndices.size(); ++ii)
        {
            const std::size_t cacheIdx = sPostbuildEmitCacheIndices[ii];
            if (cacheIdx < sMultiPartStaticBlasCache.size())
            {
                sMultiPartStaticBlasCache[cacheIdx].compactionState = StaticBlasCompactionState::PostbuildEmitted;
                sMultiPartStaticBlasCache[cacheIdx].compactionRingSlot = dxrSlot;
                sMultiPartStaticBlasCache[cacheIdx].compactionItemIdx = static_cast<UINT32>(ii);
            }
        }
        D3D12_RESOURCE_BARRIER pbToUavPre = {};
        pbToUavPre.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        pbToUavPre.Transition.pResource = ringSlot.uavScratch;
        pbToUavPre.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        pbToUavPre.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
        pbToUavPre.Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        cmdList4->ResourceBarrier(1u, &pbToUavPre);

        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC pbDesc = {};
        pbDesc.DestBuffer = ringSlot.uavScratch->GetGPUVirtualAddress();
        pbDesc.InfoType = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_COMPACTED_SIZE;
        cmdList4->EmitRaytracingAccelerationStructurePostbuildInfo(
            &pbDesc,
            static_cast<UINT>(sPostbuildEmitVas.size()),
            sPostbuildEmitVas.data());

        D3D12_RESOURCE_BARRIER pbUav = {};
        pbUav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        pbUav.UAV.pResource = ringSlot.uavScratch;
        cmdList4->ResourceBarrier(1u, &pbUav);

        D3D12_RESOURCE_BARRIER pbToCopy = {};
        pbToCopy.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        pbToCopy.Transition.pResource = ringSlot.uavScratch;
        pbToCopy.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        pbToCopy.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        pbToCopy.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
        cmdList4->ResourceBarrier(1u, &pbToCopy);

        const UINT64 copyBytes = static_cast<UINT64>(sPostbuildEmitVas.size()) *
            sizeof(D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_COMPACTED_SIZE_DESC);
        cmdList4->CopyBufferRegion(ringSlot.readback, 0ULL, ringSlot.uavScratch, 0ULL, copyBytes);

        D3D12_RESOURCE_BARRIER pbToCommon = {};
        pbToCommon.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        pbToCommon.Transition.pResource = ringSlot.uavScratch;
        pbToCommon.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        pbToCommon.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
        pbToCommon.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
        cmdList4->ResourceBarrier(1u, &pbToCommon);
        compactionPostbuildRecorded = true;
    }
    if (useDynamicSkinnedBlas)
    {
        (void)recordDynamicSkinnedBLASBuildOrUpdate(
            cmdList4, activeSkinnedVb, dynamicSkinnedTriVerts, activeRiggedIb, effRiggedIdxCount);
    }

    const bool multiPartAddrsMatch =
        useCombinedMultiPartTlas &&
        !multiPartTlasGrew &&
        (useCachedStaticFastPath
            ? ((sLastBuiltStaticSnapEpoch != 0u) &&
               (sLastBuiltStaticSnapEpoch == sCachedMultiPartStaticSnap.snapshotEpoch) &&
               (sLastBuiltStaticBlasMutationEpoch == sCachedMultiPartStaticSnap.blasCacheMutationEpoch) &&
               (sLastBuiltStaticSnapPartCount == activeStaticPartCount) &&
               (sLastBuiltSkinnedBlasAddrs == curSkinnedBlasAddrs))
            : ((sLastBuiltMultiPartBlasAddrs.size() == multiPartBlasAddrs.size()) &&
               std::equal(multiPartBlasAddrs.begin(), multiPartBlasAddrs.end(), sLastBuiltMultiPartBlasAddrs.begin())));
    const bool anySkinnedTopologyChanged =
        (skinnedRebuiltCount > 0u || skinnedRetiredCount > 0u);
    const bool anySkinnedTopologyOrPoseChanged =
        (anySkinnedTopologyChanged || skinnedRefittedCount > 0u);
    constexpr float kTlasCameraCutDistSq = 32.0f * 32.0f;
    const bool tlasCameraCut =
        sHasLastTlasBuildCamPos &&
        ((pack.mCameraPosition - sLastTlasBuildCamPos).lengthSquared() > kTlasCameraCutDistSq);
    const bool tlasLayoutMatches =
        (sLastBuiltTLASBuffer == tlasRes) &&
        (sLastBuiltTLASInstanceCount == mInstanceCount) &&
        !tlasCameraCut &&
        (sConsecutiveTlasUpdates < dxrMaxConsecutiveTlasUpdates());
    const bool canUpdateTLASInPlace = useCombinedMultiPartTlas
        ? (!needsStaticBuild && !anySkinnedTopologyChanged && multiPartAddrsMatch && tlasLayoutMatches)
        : (!needsStaticBuild &&
           !anySkinnedTopologyOrPoseChanged &&
           tlasLayoutMatches &&
           sLastBuiltMultiPartBlasAddrs.empty() &&
           (sLastBuiltTLASSlot0BLASAddress != 0ULL) &&
           (sLastBuiltTLASSlot0BLASAddress == desiredSlot0BlasAddr) &&
           (sLastBuiltTLASSlot3BLASAddress == desiredSlot3BlasAddr) &&
           (sLastBuiltTLASSkinnedTriVerts == desiredSlot3TriVerts));

    // Build or refit TLAS with dynamic instances
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS tlasInputs = {};
    tlasInputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
    tlasInputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE |
                       D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE;
    if (canUpdateTLASInPlace)
    {
        tlasInputs.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE;
    }
    tlasInputs.NumDescs = mInstanceCount;
    tlasInputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    tlasInputs.InstanceDescs = instRes->GetGPUVirtualAddress() + instanceSliceOffset;

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC tlasUpdateDesc = {};
    tlasUpdateDesc.Inputs = tlasInputs;
    tlasUpdateDesc.SourceAccelerationStructureData =
        canUpdateTLASInPlace ? tlasRes->GetGPUVirtualAddress() : 0ULL;
    tlasUpdateDesc.DestAccelerationStructureData = tlasRes->GetGPUVirtualAddress();
    tlasUpdateDesc.ScratchAccelerationStructureData = scratchRes->GetGPUVirtualAddress();

    D3D12_RESOURCE_BARRIER tlasBarrier = {};
    tlasBarrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    tlasBarrier.UAV.pResource = tlasRes;
    cmdList4->ResourceBarrier(1, &tlasBarrier);
    cmdList4->BuildRaytracingAccelerationStructure(&tlasUpdateDesc, 0, nullptr);
    cmdList4->ResourceBarrier(1, &tlasBarrier);
    if (dxrTsCanRecord)
    {
        cmdList4->EndQuery(sDxrGpuTimestampRing.queryHeap, D3D12_QUERY_TYPE_TIMESTAMP, dxrTsBase + 1u);
    }

    accelerationCpu.finish();
    NativeSceneCpuPhaseScope bindlessPrepareCpu(cpuProbe, CpuPhase::DxrBindlessPrepare);

    const bool indirectBounceActive = firedodoQueryDirectNativeDxrIndirectBounceEnabled();
    const bool rtReflectionsActive = firedodoQueryDirectNativeDxrReflectionsEnabled();
    // R78 (D1): Decouple the unread DXR shadow-mask UAV ray from the raster PCSS setting
    // RenderRTXReplaceShadows so Balanced/Cinematic/RTX Ultra do not trace wasted full-res shadow rays.
    const bool replaceShadowsActive = tActiveBridgeRenderPacket
        ? tActiveBridgeRenderPacket->settings.renderDxrTraceShadowMask
        : (gSavedSettings.controlExists("RenderDXRTraceShadowMask") &&
           static_cast<bool>(gSavedSettings.getBOOL("RenderDXRTraceShadowMask")));
    bool dispatchedBindlessCs = false;
    bool dispatchedRestirDi = false;
    bool dispatchedRadCache = false;
    ID3D12Resource* restirPublishedTex = nullptr;
    float restirCamPosThisFrame[3] = {0.0f, 0.0f, 0.0f};
    const bool bindlessInputsReady =
        hasBindlessScene &&
        dxrScene.srvHeap &&
        dxrScene.samplerHeap &&
        activeDepthRes &&
        activeThinGBufRes;
    const bool bindlessPipelineReady = bindlessInputsReady && ensureDxrBindlessComputePipeline(dev5);
    if (bindlessInputsReady && !bindlessPipelineReady)
    {
        sDxrSessionInitFailed.store(true, std::memory_order_release);
    }
    if (bindlessPipelineReady)
    {
        constexpr uint32_t kDxrDepthSrvLogicalSlot = 8201u;
        constexpr uint32_t kDxrThinGBufSrvLogicalSlot = 8202u;
        constexpr uint32_t kDxrRrDiffuseUavLogicalSlot = 8235u;
        constexpr uint32_t kDxrRrSpecularUavLogicalSlot = 8236u;
        constexpr uint32_t kDxrRrNormalsUavLogicalSlot = 8237u;
        const uint32_t reflSlot = (dxrScene.reflUavLogicalSlot != 0u) ? dxrScene.reflUavLogicalSlot : 8206u;
        const uint32_t shadowSlot = (dxrScene.shadowUavLogicalSlot != 0u) ? dxrScene.shadowUavLogicalSlot : 8207u;

        ID3D12Resource* rrDiffTex = nullptr;
        ID3D12Resource* rrSpecTex = nullptr;
        ID3D12Resource* rrNormTex = nullptr;
        ID3D12Resource* rrHitDistTex = nullptr;
        std::uint32_t rrGuideW = 0u;
        std::uint32_t rrGuideH = 0u;
        const bool dlssRrActiveForGuides =
            firedodoIsStagedDlssRrRuntimeAvailable() &&
            isDLSSRREnabled();
        const bool writeRrGuides =
            firedodoQueryDirectNativeRrGuideResourcesV1(&rrDiffTex, &rrSpecTex, &rrNormTex, &rrGuideW, &rrGuideH, &rrHitDistTex) &&
            rrDiffTex != nullptr &&
            rrSpecTex != nullptr &&
            rrNormTex != nullptr &&
            rrGuideW == w &&
            rrGuideH == h;
        const bool writeRrHitDist = writeRrGuides && (rrHitDistTex != nullptr);
        const bool splitDiffGiActive = (diffGi12 != nullptr) && indirectBounceActive;

        const std::uint32_t activePtTier = firedodoGetActiveDxrQualityTier();
        const std::int32_t activePtUserMode = firedodoGetActiveDxrQualityUserMode();
        const bool ptSoftVramRelease = firedodoIsNativePtVramSoftPressure();
        const bool multiBounceSettingEnabled = firedodoQueryDirectNativeDxrMultiBounceGiEnabled();
        const bool retireRadCacheNow =
            !multiBounceSettingEnabled ||
            (activePtTier < 3u && (ptSoftVramRelease || activePtUserMode == 1 || activePtUserMode == 2));
        if (retireRadCacheNow && sDxrRadCacheResources.hasResources())
        {
            (void)sDxrRadCacheResources.retireFenceSafe(
                mD3D12Device, mD3D12Queue,
                mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                mD3D12PresentCount);
            publishDxrBridgeTlasAndRtVramBytes(
                mTLASSize, mBLASSize, mRTReflectionSharedD3D12, mRTShadowSharedD3D12, mRTTexWidth, mRTTexHeight);
        }
        const bool wantMultiBounceGi =
            multiBounceSettingEnabled &&
            indirectBounceActive &&
            (activePtTier >= 3u) &&
            (sDxrRadCacheResolvePso != nullptr);
        if (!wantMultiBounceGi && sDxrRadCacheResources.hasResources())
        {
            // Keep the 24 MB cache allocated across brief Auto downshifts to avoid churn,
            // but mark history invalid so re-entering Tier 3 cleanly resets stale cells.
            sDxrRadCacheResources.historyValid = false;
        }
        bool radCacheReady = false;
        if (wantMultiBounceGi)
        {
            const bool hadRadCache = sDxrRadCacheResources.hasResources();
            radCacheReady = sDxrRadCacheResources.ensureReady(dev5);
            if (radCacheReady && !hadRadCache)
            {
                publishDxrBridgeTlasAndRtVramBytes(
                    mTLASSize, mBLASSize, mRTReflectionSharedD3D12, mRTShadowSharedD3D12, mRTTexWidth, mRTTexHeight);
            }
        }

        const bool restirSettingEnabled = firedodoQueryDirectNativeDxrRestirDiEnabled();
        const bool retireRestirNow =
            !restirSettingEnabled ||
            (activePtTier < 2u && (ptSoftVramRelease || activePtUserMode == 1));
        if (retireRestirNow && sDxrRestirDiResources.hasResources())
        {
            (void)sDxrRestirDiResources.retireFenceSafe(
                mD3D12Device, mD3D12Queue,
                mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                mD3D12PresentCount);
            publishDxrBridgeTlasAndRtVramBytes(
                mTLASSize, mBLASSize, mRTReflectionSharedD3D12, mRTShadowSharedD3D12, mRTTexWidth, mRTTexHeight);
        }
        const bool wantRestirDi =
            restirSettingEnabled &&
            (activePtTier >= 2u) &&
            (dxrScene.restirOpaqueActive != 0u) &&
            (dxrScene.punctualLightCount > 0u) &&
            (activeVelocityRes != nullptr) &&
            (sDxrRestirTemporalPso != nullptr) &&
            (sDxrRestirSpatialShadePso != nullptr);
        const bool wantRestirDenoise = wantRestirDi && !dlssRrActiveForGuides && (sDxrRestirDenoisePso != nullptr);
        bool restirDiReady = false;
        if (wantRestirDi)
        {
            restirDiReady = sDxrRestirDiResources.ensureReady(
                dev5, w, h, wantRestirDenoise,
                mD3D12Device, mD3D12Queue,
                mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                mD3D12PresentCount);
            if (restirDiReady)
            {
                publishDxrBridgeTlasAndRtVramBytes(
                    mTLASSize, mBLASSize, mRTReflectionSharedD3D12, mRTShadowSharedD3D12, mRTTexWidth, mRTTexHeight);
            }
        }
        const bool runRestirDenoise =
            restirDiReady && wantRestirDenoise && (sDxrRestirDiResources.diDenoisedTex != nullptr);

        uint32_t maxSlotNeeded = std::max(
            std::max(reflSlot, shadowSlot),
            std::max(kDxrDepthSrvLogicalSlot, kDxrThinGBufSrvLogicalSlot));
        if (writeRrGuides)
        {
            maxSlotNeeded = std::max(maxSlotNeeded, kDxrRrNormalsUavLogicalSlot);
        }
        if (writeRrHitDist)
        {
            maxSlotNeeded = std::max(maxSlotNeeded, kDirectNativeDxrRrHitDistUavSlot);
        }
        if (splitDiffGiActive)
        {
            maxSlotNeeded = std::max(maxSlotNeeded, kDirectNativeDxrDiffGiUavSlot);
        }
        if (restirDiReady)
        {
            maxSlotNeeded = std::max(maxSlotNeeded, kDirectNativeDxrRestirDenoisedUavSlot);
        }
        if (radCacheReady)
        {
            maxSlotNeeded = std::max(maxSlotNeeded, kDirectNativeDxrRadCacheResolvedUavSlot);
        }
        const D3D12_DESCRIPTOR_HEAP_DESC srvHeapDesc = dxrScene.srvHeap->GetDesc();

        if (srvHeapDesc.Type == D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV &&
            (static_cast<uint64_t>(dxrScene.srvFrameDescriptorBase) + static_cast<uint64_t>(maxSlotNeeded)) <
                static_cast<uint64_t>(srvHeapDesc.NumDescriptors))
        {
            const UINT incSize = dev5->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            const D3D12_CPU_DESCRIPTOR_HANDLE cpuBase = dxrScene.srvHeap->GetCPUDescriptorHandleForHeapStart();
            auto slotCpuHandle = [&](uint32_t logicalSlot) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE
            {
                D3D12_CPU_DESCRIPTOR_HANDLE h = cpuBase;
                h.ptr += static_cast<SIZE_T>(dxrScene.srvFrameDescriptorBase + logicalSlot) *
                         static_cast<SIZE_T>(incSize);
                return h;
            };

            const DXGI_FORMAT rawDepthFmt = activeDepthRes->GetDesc().Format;
            DXGI_FORMAT depthSrvFmt = DXGI_FORMAT_R32_FLOAT;
            if (rawDepthFmt == DXGI_FORMAT_R24G8_TYPELESS || rawDepthFmt == DXGI_FORMAT_D24_UNORM_S8_UINT)
            {
                depthSrvFmt = DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
            }
            else if (rawDepthFmt == DXGI_FORMAT_R16_TYPELESS || rawDepthFmt == DXGI_FORMAT_D16_UNORM)
            {
                depthSrvFmt = DXGI_FORMAT_R16_UNORM;
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC depthSrvDesc = {};
            depthSrvDesc.Format = depthSrvFmt;
            depthSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            depthSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            depthSrvDesc.Texture2D.MipLevels = 1u;
            dev5->CreateShaderResourceView(activeDepthRes, &depthSrvDesc, slotCpuHandle(kDxrDepthSrvLogicalSlot));

            DXGI_FORMAT thinSrvFmt = activeThinGBufRes->GetDesc().Format;
            if (thinSrvFmt == DXGI_FORMAT_UNKNOWN || thinSrvFmt == DXGI_FORMAT_R10G10B10A2_TYPELESS)
            {
                thinSrvFmt = DXGI_FORMAT_R10G10B10A2_UNORM;
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC thinSrvDesc = {};
            thinSrvDesc.Format = thinSrvFmt;
            thinSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            thinSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            thinSrvDesc.Texture2D.MipLevels = 1u;
            dev5->CreateShaderResourceView(activeThinGBufRes, &thinSrvDesc, slotCpuHandle(kDxrThinGBufSrvLogicalSlot));

            D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc = {};
            const DXGI_FORMAT reflResFmt = refl12->GetDesc().Format;
            uavDesc.Format = (reflResFmt != DXGI_FORMAT_UNKNOWN && reflResFmt != DXGI_FORMAT_R8G8B8A8_TYPELESS)
                ? reflResFmt
                : DXGI_FORMAT_R16G16B16A16_FLOAT;
            uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            uavDesc.Texture2D.MipSlice = 0u;
            dev5->CreateUnorderedAccessView(refl12, nullptr, &uavDesc, slotCpuHandle(reflSlot));

            const DXGI_FORMAT shadowResFmt = shadow12->GetDesc().Format;
            uavDesc.Format = (shadowResFmt != DXGI_FORMAT_UNKNOWN && shadowResFmt != DXGI_FORMAT_R8G8B8A8_TYPELESS)
                ? shadowResFmt
                : DXGI_FORMAT_R8G8B8A8_UNORM;
            dev5->CreateUnorderedAccessView(shadow12, nullptr, &uavDesc, slotCpuHandle(shadowSlot));

            if (splitDiffGiActive)
            {
                D3D12_UNORDERED_ACCESS_VIEW_DESC diffUavDesc = {};
                diffUavDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                diffUavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
                diffUavDesc.Texture2D.MipSlice = 0u;
                dev5->CreateUnorderedAccessView(diffGi12, nullptr, &diffUavDesc, slotCpuHandle(kDirectNativeDxrDiffGiUavSlot));
            }

            if (writeRrGuides)
            {
                D3D12_UNORDERED_ACCESS_VIEW_DESC rrUavDesc = {};
                rrUavDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                rrUavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
                rrUavDesc.Texture2D.MipSlice = 0u;
                dev5->CreateUnorderedAccessView(rrDiffTex, nullptr, &rrUavDesc, slotCpuHandle(kDxrRrDiffuseUavLogicalSlot));
                dev5->CreateUnorderedAccessView(rrSpecTex, nullptr, &rrUavDesc, slotCpuHandle(kDxrRrSpecularUavLogicalSlot));
                dev5->CreateUnorderedAccessView(rrNormTex, nullptr, &rrUavDesc, slotCpuHandle(kDxrRrNormalsUavLogicalSlot));
                if (writeRrHitDist)
                {
                    rrUavDesc.Format = DXGI_FORMAT_R16_FLOAT;
                    dev5->CreateUnorderedAccessView(rrHitDistTex, nullptr, &rrUavDesc, slotCpuHandle(kDirectNativeDxrRrHitDistUavSlot));
                }
            }
            if (radCacheReady)
            {
                D3D12_UNORDERED_ACCESS_VIEW_DESC rcUavDesc = {};
                rcUavDesc.Format = DXGI_FORMAT_UNKNOWN;
                rcUavDesc.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
                rcUavDesc.Buffer.FirstElement = 0u;
                rcUavDesc.Buffer.NumElements = DxrRadCacheResources::kCapacity;
                rcUavDesc.Buffer.StructureByteStride = 16u;
                dev5->CreateUnorderedAccessView(
                    sDxrRadCacheResources.keysBuf, nullptr, &rcUavDesc, slotCpuHandle(kDirectNativeDxrRadCacheKeysUavSlot));
                dev5->CreateUnorderedAccessView(
                    sDxrRadCacheResources.accumBuf, nullptr, &rcUavDesc, slotCpuHandle(kDirectNativeDxrRadCacheAccumUavSlot));
                dev5->CreateUnorderedAccessView(
                    sDxrRadCacheResources.resolvedBuf, nullptr, &rcUavDesc, slotCpuHandle(kDirectNativeDxrRadCacheResolvedUavSlot));

                D3D12_SHADER_RESOURCE_VIEW_DESC rcSrvDesc = {};
                rcSrvDesc.Format = DXGI_FORMAT_UNKNOWN;
                rcSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
                rcSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                rcSrvDesc.Buffer.FirstElement = 0u;
                rcSrvDesc.Buffer.NumElements = DxrRadCacheResources::kCapacity;
                rcSrvDesc.Buffer.StructureByteStride = 16u;
                dev5->CreateShaderResourceView(
                    sDxrRadCacheResources.resolvedBuf, &rcSrvDesc, slotCpuHandle(kDirectNativeDxrRadCacheResolvedSrvSlot));
            }
            if (restirDiReady)
            {
                D3D12_SHADER_RESOURCE_VIEW_DESC velSrvDesc = {};
                velSrvDesc.Format = DXGI_FORMAT_R16G16_FLOAT;
                velSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                velSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                velSrvDesc.Texture2D.MipLevels = 1u;
                dev5->CreateShaderResourceView(activeVelocityRes, &velSrvDesc, slotCpuHandle(kDirectNativeDxrVelocitySrvSlot));

                D3D12_SHADER_RESOURCE_VIEW_DESC resSrvDesc = {};
                resSrvDesc.Format = DXGI_FORMAT_R32G32B32A32_UINT;
                resSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                resSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                resSrvDesc.Texture2D.MipLevels = 1u;
                dev5->CreateShaderResourceView(
                    sDxrRestirDiResources.resHistoryTex, &resSrvDesc, slotCpuHandle(kDirectNativeDxrRestirHistSrvSlot));
                dev5->CreateShaderResourceView(
                    sDxrRestirDiResources.resTempTex, &resSrvDesc, slotCpuHandle(kDirectNativeDxrRestirTempSrvSlot));

                D3D12_UNORDERED_ACCESS_VIEW_DESC resUavDesc = {};
                resUavDesc.Format = DXGI_FORMAT_R32G32B32A32_UINT;
                resUavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
                resUavDesc.Texture2D.MipSlice = 0u;
                dev5->CreateUnorderedAccessView(
                    sDxrRestirDiResources.resHistoryTex, nullptr, &resUavDesc, slotCpuHandle(kDirectNativeDxrRestirHistUavSlot));
                dev5->CreateUnorderedAccessView(
                    sDxrRestirDiResources.resTempTex, nullptr, &resUavDesc, slotCpuHandle(kDirectNativeDxrRestirTempUavSlot));

                D3D12_SHADER_RESOURCE_VIEW_DESC diOutSrvDesc = {};
                diOutSrvDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                diOutSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                diOutSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                diOutSrvDesc.Texture2D.MipLevels = 1u;
                dev5->CreateShaderResourceView(
                    sDxrRestirDiResources.diRawOutTex, &diOutSrvDesc, slotCpuHandle(kDirectNativeDxrRestirOutSrvSlot));

                D3D12_UNORDERED_ACCESS_VIEW_DESC diOutUavDesc = {};
                diOutUavDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                diOutUavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
                diOutUavDesc.Texture2D.MipSlice = 0u;
                dev5->CreateUnorderedAccessView(
                    sDxrRestirDiResources.diRawOutTex, nullptr, &diOutUavDesc, slotCpuHandle(kDirectNativeDxrRestirOutUavSlot));
                if (runRestirDenoise)
                {
                    dev5->CreateUnorderedAccessView(
                        sDxrRestirDiResources.diDenoisedTex, nullptr, &diOutUavDesc,
                        slotCpuHandle(kDirectNativeDxrRestirDenoisedUavSlot));
                }
            }

            FiredodoFrameGenInputsV2 fgProbe = {};
            const bool hasFgProbe = firedodoQueryDirectNativeFrameGenInputsV2(&fgProbe);
            const uint32_t reverseZFlag = hasFgProbe ? (fgProbe.reverseZ ? 1u : 0u) : 1u;

            const UINT64 sliceByteOffset = static_cast<UINT64>(sDXRInstanceSliceSlot) * 256ULL;

            // Populate 256B DxrBindlessFrameCBData slice
            DxrBindlessFrameCBData cbData = {};
            double invVpNormSq = 0.0;
            for (int mi = 0; mi < 16; ++mi)
            {
                const float v = dxrScene.invViewProj[mi];
                if (std::isfinite(v))
                {
                    cbData.uDxrInvViewProj[mi] = v;
                    invVpNormSq += static_cast<double>(v) * static_cast<double>(v);
                }
            }
            if (invVpNormSq < 1e-12)
            {
                cbData.uDxrInvViewProj[0] = 1.0f;
                cbData.uDxrInvViewProj[5] = 1.0f;
                cbData.uDxrInvViewProj[10] = 1.0f;
                cbData.uDxrInvViewProj[15] = 1.0f;
            }

            const float camOx = std::isfinite(dxrScene.cameraOriginWorld[0]) ? dxrScene.cameraOriginWorld[0] : pack.mCameraPosition.mV[0];
            const float camOy = std::isfinite(dxrScene.cameraOriginWorld[1]) ? dxrScene.cameraOriginWorld[1] : pack.mCameraPosition.mV[1];
            const float camOz = std::isfinite(dxrScene.cameraOriginWorld[2]) ? dxrScene.cameraOriginWorld[2] : pack.mCameraPosition.mV[2];
            cbData.uDxrCameraOriginAndRoughCut[0] = camOx;
            cbData.uDxrCameraOriginAndRoughCut[1] = camOy;
            cbData.uDxrCameraOriginAndRoughCut[2] = camOz;
            cbData.uDxrCameraOriginAndRoughCut[3] =
                (dxrScene.cameraOriginWorld[3] > 0.01f && std::isfinite(dxrScene.cameraOriginWorld[3]))
                    ? dxrScene.cameraOriginWorld[3]
                    : 0.35f;

            float sunX = dxrScene.sunDirWorld[0];
            float sunY = dxrScene.sunDirWorld[1];
            float sunZ = dxrScene.sunDirWorld[2];
            const float sunLenSq = sunX * sunX + sunY * sunY + sunZ * sunZ;
            if (!std::isfinite(sunLenSq) || sunLenSq < 1e-6f)
            {
                sunX = 0.40824829f;
                sunY = 0.40824829f;
                sunZ = 0.81649658f;
            }
            cbData.uDxrSunDirAndMaxDist[0] = sunX;
            cbData.uDxrSunDirAndMaxDist[1] = sunY;
            cbData.uDxrSunDirAndMaxDist[2] = sunZ;
            cbData.uDxrSunDirAndMaxDist[3] =
                (dxrScene.sunDirWorld[3] > 1.0f && std::isfinite(dxrScene.sunDirWorld[3]))
                    ? dxrScene.sunDirWorld[3]
                    : 256.0f;

            // Root SRVs retain the full arena base. The shader bounds use absolute ends.
            std::uint32_t maxStaticEndVert = useStaticArenaBlas
                ? static_cast<std::uint32_t>(staticRange.baseVertex) + staticVerts
                : 24u;
            std::uint32_t maxStaticEndIdx = useStaticArenaBlas
                ? staticRange.firstIndex + staticIndices
                : 36u;
            if (useStaticArenaBlas && !activeStaticParts.empty())
            {
                if (reusedCachedStaticSnap)
                {
                    maxStaticEndVert = sCachedMultiPartStaticSnap.maxEndVert;
                    maxStaticEndIdx = sCachedMultiPartStaticSnap.maxEndIdx;
                }
                else
                {
                    maxStaticEndVert = 0u;
                    maxStaticEndIdx = 0u;
                    for (const auto& part : activeStaticParts)
                    {
                        const std::uint32_t bv = static_cast<std::uint32_t>(std::max<std::int32_t>(0, part.range.baseVertex));
                        maxStaticEndVert = std::max(maxStaticEndVert, bv + part.range.vertexCount);
                        maxStaticEndIdx = std::max(maxStaticEndIdx, part.range.firstIndex + part.range.indexCount);
                    }
                }
            }
            cbData.uDxrGeomCounts[0] = maxStaticEndVert;
            cbData.uDxrGeomCounts[1] = maxStaticEndIdx;
            std::uint32_t maxSkinnedEndVert = useDynamicSkinnedBlas ? dynamicSkinnedTriVerts : 24u;
            std::uint32_t maxSkinnedEndIdx = useDynamicSkinnedBlas ? effRiggedIdxCount : 36u;
            if (useSkinnedMultiPartBlas)
            {
                maxSkinnedEndVert = 0u;
                maxSkinnedEndIdx = 0u;
                for (const auto& part : skinnedParts)
                {
                    const std::uint32_t bv = static_cast<std::uint32_t>(std::max<std::int32_t>(0, part.range.baseVertex));
                    maxSkinnedEndVert = std::max(maxSkinnedEndVert, bv + part.range.vertexCount);
                    maxSkinnedEndIdx = std::max(maxSkinnedEndIdx, part.range.firstIndex + part.range.indexCount);
                }
            }
            cbData.uDxrGeomCounts[2] = maxSkinnedEndVert;
            cbData.uDxrGeomCounts[3] = maxSkinnedEndIdx;

            // Auto-detect whether invViewProj unprojects into camera-relative space (near-plane center ~0)
            // or world space (near-plane center ~cameraOriginWorld).
            const float zNearClip = reverseZFlag ? 1.0f : 0.0f;
            const float unprojW = cbData.uDxrInvViewProj[12 + 2] * zNearClip + cbData.uDxrInvViewProj[12 + 3];
            uint32_t addCamOriginFlag = 1u;
            if (std::fabs(unprojW) > 1e-6f)
            {
                const float invW = 1.0f / unprojW;
                const float ux = (cbData.uDxrInvViewProj[0 + 2] * zNearClip + cbData.uDxrInvViewProj[0 + 3]) * invW;
                const float uy = (cbData.uDxrInvViewProj[4 + 2] * zNearClip + cbData.uDxrInvViewProj[4 + 3]) * invW;
                const float uz = (cbData.uDxrInvViewProj[8 + 2] * zNearClip + cbData.uDxrInvViewProj[8 + 3]) * invW;
                const float distOriginSq = ux * ux + uy * uy + uz * uz;
                const float dxCam = ux - camOx;
                const float dyCam = uy - camOy;
                const float dzCam = uz - camOz;
                const float distCamSq = dxCam * dxCam + dyCam * dyCam + dzCam * dzCam;
                if (distCamSq + 1.0f < distOriginSq)
                {
                    addCamOriginFlag = 0u;
                }
            }
            const bool wantMultiPartStaticMeta = useCombinedMultiPartTlas;
            bool hasMultiPartMetaUploaded = false;
            bool hasMultiPartExtrasSrv = false;
            D3D12_GPU_VIRTUAL_ADDRESS metaGpuVa = 0ULL;
            uint32_t effectiveInstanceCount = 4u;

            if (wantMultiPartStaticMeta)
            {
                const UINT sliceIdx = static_cast<UINT>(sDXRInstanceSliceSlot);
                const UINT partCount32 = static_cast<UINT>(activeStaticPartCount + activeSkinnedPartCount);
                const UINT reservePartCount32 = std::max<UINT>(partCount32, mInstanceCount);
                const UINT64 metaBytes = static_cast<UINT64>(partCount32) * sizeof(FiredodoGpuInstanceMetaV1);
                const UINT64 extrasBytes = static_cast<UINT64>(partCount32) * sizeof(float) * 4ULL;
                const UINT64 reserveMetaBytes = static_cast<UINT64>(reservePartCount32) * sizeof(FiredodoGpuInstanceMetaV1);
                const UINT64 reserveExtrasBytes = static_cast<UINT64>(reservePartCount32) * sizeof(float) * 4ULL;
                if (ensureDxrUploadBufferSlice(
                        dev5, sliceIdx, reserveMetaBytes, sDxrMultiPartMetaUpload, sDxrMultiPartMetaMapped, sDxrMultiPartMetaCap,
                        mD3D12Device, mD3D12Queue, mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                        mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                        mD3D12PresentCount, "dxr-multipart-meta") &&
                    ensureDxrUploadBufferSlice(
                        dev5, sliceIdx, reserveExtrasBytes, sDxrMultiPartExtrasUpload, sDxrMultiPartExtrasMapped, sDxrMultiPartExtrasCap,
                        mD3D12Device, mD3D12Queue, mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                        mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                        mD3D12PresentCount, "dxr-multipart-extras"))
                {
                    auto& msl = sDxrMetaExtrasSliceCache[sliceIdx];
                    const bool havePackedStaticMetaExtras =
                        (sCachedMultiPartStaticSnap.snapshotEpoch != 0u) &&
                        (activeStaticPartCount > 0u) &&
                        (sCachedMultiPartStaticSnap.packedMeta.size() == activeStaticPartCount) &&
                        (sCachedMultiPartStaticSnap.packedExtras.size() == activeStaticPartCount * 4u) &&
                        (reusedCachedStaticSnap || activeStaticPartsPtr == &staticParts);
                    const std::uint64_t curMetaSnapEpoch = havePackedStaticMetaExtras
                        ? sCachedMultiPartStaticSnap.snapshotEpoch
                        : 0u;
                    const bool staticMetaExtrasResident =
                        useDxrInstCache &&
                        havePackedStaticMetaExtras &&
                        curMetaSnapEpoch != 0u &&
                        msl.metaRes == sDxrMultiPartMetaUpload[sliceIdx] &&
                        msl.extrasRes == sDxrMultiPartExtrasUpload[sliceIdx] &&
                        msl.staticSnapEpoch == curMetaSnapEpoch &&
                        msl.staticPartCount == activeStaticPartCount;

                    static thread_local std::vector<FiredodoGpuInstanceMetaV1> sSkinnedMetaStagingRam;
                    static thread_local std::vector<float> sSkinnedExtrasStagingRam;
                    if (activeSkinnedPartCount > 0u)
                    {
                        sSkinnedMetaStagingRam.resize(activeSkinnedPartCount);
                        sSkinnedExtrasStagingRam.resize(activeSkinnedPartCount * 4u);
                        for (std::size_t si = 0u; si < activeSkinnedPartCount; ++si)
                        {
                            sSkinnedMetaStagingRam[si] = skinnedParts[si].instanceMeta;
                            std::memcpy(
                                &sSkinnedExtrasStagingRam[si * 4u],
                                skinnedParts[si].hdrMaterialExtras,
                                sizeof(float) * 4u);
                        }
                    }

                    if (staticMetaExtrasResident && activeSkinnedPartCount == 0u)
                    {
                        hasMultiPartMetaUploaded = true;
                        metaGpuVa = sDxrMultiPartMetaUpload[sliceIdx]->GetGPUVirtualAddress();
                        effectiveInstanceCount = partCount32;
                    }
                    else
                    {
                        uint8_t* dstMeta = mapDxrUploadPersistent(
                            sDxrMultiPartMetaUpload[sliceIdx], sDxrMultiPartMetaMapped[sliceIdx]);
                        if (dstMeta)
                        {
                            if (staticMetaExtrasResident)
                            {
                                const SIZE_T writeBeg = activeStaticPartCount * sizeof(FiredodoGpuInstanceMetaV1);
                                std::memcpy(
                                    dstMeta + writeBeg,
                                    sSkinnedMetaStagingRam.data(),
                                    activeSkinnedPartCount * sizeof(FiredodoGpuInstanceMetaV1));
                            }
                            else if (havePackedStaticMetaExtras)
                            {
                                std::memcpy(
                                    dstMeta,
                                    sCachedMultiPartStaticSnap.packedMeta.data(),
                                    activeStaticPartCount * sizeof(FiredodoGpuInstanceMetaV1));
                                if (activeSkinnedPartCount > 0u)
                                {
                                    std::memcpy(
                                        dstMeta + activeStaticPartCount * sizeof(FiredodoGpuInstanceMetaV1),
                                        sSkinnedMetaStagingRam.data(),
                                        activeSkinnedPartCount * sizeof(FiredodoGpuInstanceMetaV1));
                                }
                            }
                            else
                            {
                                for (UINT i = 0u; i < partCount32; ++i)
                                {
                                    const FiredodoGpuInstanceMetaV1& srcMeta = (i < activeStaticPartCount)
                                        ? activeStaticParts[i].instanceMeta
                                        : skinnedParts[i - activeStaticPartCount].instanceMeta;
                                    std::memcpy(
                                        dstMeta + static_cast<std::size_t>(i) * sizeof(FiredodoGpuInstanceMetaV1),
                                        &srcMeta,
                                        sizeof(FiredodoGpuInstanceMetaV1));
                                }
                            }
                            (void)metaBytes;
                            hasMultiPartMetaUploaded = true;
                            metaGpuVa = sDxrMultiPartMetaUpload[sliceIdx]->GetGPUVirtualAddress();
                            effectiveInstanceCount = partCount32;
                        }
                    }

                    bool extrasReady = false;
                    if (staticMetaExtrasResident && activeSkinnedPartCount == 0u)
                    {
                        extrasReady = true;
                    }
                    else
                    {
                        uint8_t* dstExtras = mapDxrUploadPersistent(
                            sDxrMultiPartExtrasUpload[sliceIdx], sDxrMultiPartExtrasMapped[sliceIdx]);
                        if (dstExtras)
                        {
                            if (staticMetaExtrasResident)
                            {
                                const SIZE_T writeBeg = activeStaticPartCount * sizeof(float) * 4u;
                                std::memcpy(
                                    dstExtras + writeBeg,
                                    sSkinnedExtrasStagingRam.data(),
                                    activeSkinnedPartCount * sizeof(float) * 4u);
                            }
                            else if (havePackedStaticMetaExtras)
                            {
                                std::memcpy(
                                    dstExtras,
                                    sCachedMultiPartStaticSnap.packedExtras.data(),
                                    activeStaticPartCount * sizeof(float) * 4u);
                                if (activeSkinnedPartCount > 0u)
                                {
                                    std::memcpy(
                                        dstExtras + activeStaticPartCount * sizeof(float) * 4u,
                                        sSkinnedExtrasStagingRam.data(),
                                        activeSkinnedPartCount * sizeof(float) * 4u);
                                }
                            }
                            else
                            {
                                for (UINT i = 0u; i < partCount32; ++i)
                                {
                                    const float* srcExtras = (i < activeStaticPartCount)
                                        ? activeStaticParts[i].hdrMaterialExtras
                                        : skinnedParts[i - activeStaticPartCount].hdrMaterialExtras;
                                    std::memcpy(
                                        dstExtras + static_cast<std::size_t>(i) * sizeof(float) * 4u,
                                        srcExtras,
                                        sizeof(float) * 4u);
                                }
                            }
                            (void)extrasBytes;
                            extrasReady = true;
                        }
                    }

                    if (hasMultiPartMetaUploaded && extrasReady)
                    {
                        if (useDxrInstCache && havePackedStaticMetaExtras && curMetaSnapEpoch != 0u)
                        {
                            msl.metaRes = sDxrMultiPartMetaUpload[sliceIdx];
                            msl.extrasRes = sDxrMultiPartExtrasUpload[sliceIdx];
                            msl.staticSnapEpoch = curMetaSnapEpoch;
                            msl.staticPartCount = activeStaticPartCount;
                        }
                        else
                        {
                            msl = {};
                        }
                    }
                    else
                    {
                        msl = {};
                    }

                    if (extrasReady)
                    {
                        D3D12_SHADER_RESOURCE_VIEW_DESC extrasSrv = {};
                        extrasSrv.Format = DXGI_FORMAT_UNKNOWN;
                        extrasSrv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
                        extrasSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                        extrasSrv.Buffer.FirstElement = 0u;
                        extrasSrv.Buffer.NumElements = partCount32;
                        extrasSrv.Buffer.StructureByteStride = sizeof(float) * 4u;
                        dev5->CreateShaderResourceView(
                            sDxrMultiPartExtrasUpload[sliceIdx],
                            &extrasSrv,
                            slotCpuHandle(kDirectNativeDxrMetaExtrasSrvSlot));
                        hasMultiPartExtrasSrv = true;
                    }
                }
            }

            const uint32_t dxrAlphaCapPackedFlags =
                firedodo_d3d12_dxr_alpha_and_rg::packDxrAlphaStepCapsToFlags(
                    firedodo_d3d12_dxr_alpha_and_rg::activeDxrAlphaMaxHits());
            firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.dxrAlphaDispatches.fetch_add(1u, std::memory_order_relaxed);
            cbData.uDxrFlags[0] = reverseZFlag |
                (writeRrGuides ? 16u : 0u) |
                (replaceShadowsActive ? 32u : 0u) |
                (rtReflectionsActive ? 64u : 0u) |
                dxrAlphaCapPackedFlags;
            cbData.uDxrFlags[1] = addCamOriginFlag;
            const uint32_t dxrDrawTexMatCount = std::min<uint32_t>(
                firedodoQueryDirectNativeDxrDrawTexMatrixCount(), 0xFFFFu);
            const bool hasPrimaryAlbedoGBufSrv = (dxrScene.primaryAlbedoResource != nullptr);
            const bool restirShadowedSecondary =
                restirSettingEnabled && (dxrScene.punctualLightCount > 0u);
            cbData.uDxrFlags[2] =
                (hasMultiPartExtrasSrv ? 1u : 0u) |
                (hasPrimaryAlbedoGBufSrv ? 2u : 0u) |
                ((restirDiReady || restirShadowedSecondary) ? 4u : 0u) |
                (dxrDrawTexMatCount << 16u);
            cbData.uDxrFlags[3] = static_cast<uint32_t>(mD3D12PresentCount & 0xFFFFFFFFULL);

            float indirectSunRad[3] = { 1.0f, 1.0f, 1.0f };
            // R78 (D5): Populate live EEP sun radiance for DXR reflections as well as indirect bounce.
            if (indirectBounceActive || rtReflectionsActive)
            {
                firedodoQueryDirectNativeDxrSunRadianceRgb(indirectSunRad);
            }
            cbData.uDxrIndirectParams[0] = indirectBounceActive ? 1.0f : 0.0f;
            cbData.uDxrIndirectParams[1] = indirectSunRad[0];
            cbData.uDxrIndirectParams[2] = indirectSunRad[1];
            cbData.uDxrIndirectParams[3] = indirectSunRad[2];
            // R84 (DXR 6.1): Populate live region water plane height and EEP water fog color for analytic water hits.
            firedodoQueryDirectNativeDxrWaterParams(cbData.uDxrWaterParams, cbData.uDxrWaterFogColor);
            // Wildfire R154 (PT Steg 2): Populate ReSTIR DI frame parameters and camera-cut history guard.
            restirCamPosThisFrame[0] = camOx;
            restirCamPosThisFrame[1] = camOy;
            restirCamPosThisFrame[2] = camOz;
            bool restirHistoryValidNow = false;
            if (restirDiReady && sDxrRestirDiResources.historyValid && !tlasCameraCut && sDxrRestirDiResources.hasLastCamPos)
            {
                const float dcx = camOx - sDxrRestirDiResources.lastCamPos[0];
                const float dcy = camOy - sDxrRestirDiResources.lastCamPos[1];
                const float dcz = camOz - sDxrRestirDiResources.lastCamPos[2];
                restirHistoryValidNow = ((dcx * dcx + dcy * dcy + dcz * dcz) <= 25.0f);
            }
            cbData.uDxrRestirParams0[0] = static_cast<float>(std::min<uint32_t>(dxrScene.punctualLightCount, 128u));
            cbData.uDxrRestirParams0[1] = restirHistoryValidNow ? 1.0f : 0.0f;
            cbData.uDxrRestirParams0[2] = (dxrScene.camNearZ > 0.0f && std::isfinite(dxrScene.camNearZ)) ? dxrScene.camNearZ : 0.1f;
            cbData.uDxrRestirParams0[3] = (dxrScene.camFarZ > 1.0f && std::isfinite(dxrScene.camFarZ)) ? dxrScene.camFarZ : 1024.0f;
            for (int mi = 0; mi < 4; ++mi)
            {
                cbData.uDxrRestirSlotChangedMask[mi] = dxrScene.restirLightSlotChangedMask[mi];
            }
            // Wildfire R155 (PT Steg 4): Populate Multi-Bounce GI + World-Space Hash Radiance Cache parameters.
            bool radCacheResetNow = !sDxrRadCacheResources.historyValid || tlasCameraCut || !sDxrRadCacheResources.hasLastCamPos;
            if (!radCacheResetNow)
            {
                const float rdx = camOx - sDxrRadCacheResources.lastCamPos[0];
                const float rdy = camOy - sDxrRadCacheResources.lastCamPos[1];
                const float rdz = camOz - sDxrRadCacheResources.lastCamPos[2];
                radCacheResetNow = ((rdx * rdx + rdy * rdy + rdz * rdz) > 576.0f);
            }
            cbData.uDxrMultiBounceParams[0] = wantMultiBounceGi ? 1.0f : 0.0f;
            cbData.uDxrMultiBounceParams[1] = 0.35f; // base voxel cell size in meters
            cbData.uDxrMultiBounceParams[2] = radCacheResetNow ? 1.0f : 0.0f;
            cbData.uDxrMultiBounceParams[3] = 1.0f; // multi-bounce intensity
            cbData.uDxrRadCacheParams[0] = radCacheReady ? DxrRadCacheResources::kCapacity : 0u;
            cbData.uDxrRadCacheParams[1] = 30u; // staleness eviction age in frames
            cbData.uDxrRadCacheParams[2] =
                (writeRrHitDist ? 1u : 0u) |
                (radCacheReady ? 2u : 0u) |
                (wantMultiBounceGi ? 4u : 0u) |
                (splitDiffGiActive ? 8u : 0u);
            cbData.uDxrRadCacheParams[3] = ++sDxrRadCacheResources.frameCounter;

            uint8_t* cbMapped = mapDxrUploadPersistent(sDxrBindlessCbUpload, sDxrBindlessCbMapped);
            if (cbMapped)
            {
                std::memcpy(cbMapped + sliceByteOffset, &cbData, sizeof(DxrBindlessFrameCBData));
            }

            // Populate 4-entry fallback FiredodoGpuInstanceMetaV1 slice matching TLAS InstanceIDs 0..3
            if (!hasMultiPartMetaUploaded)
            {
                uint8_t* metaMapped = mapDxrUploadPersistent(sDxrFallbackMetaUpload, sDxrFallbackMetaMapped);
                if (metaMapped)
                {
                    FiredodoGpuInstanceMetaV1 fallbackMeta[4] = {};
                    for (uint32_t mi = 0u; mi < 4u; ++mi)
                    {
                        fallbackMeta[mi].vbArenaKind = 0u;
                        fallbackMeta[mi].firstIndex = 0u;
                        fallbackMeta[mi].baseVertex = 0;
                        fallbackMeta[mi].baseColorHeapIdx = 0u; // White procedural default
                        fallbackMeta[mi].normalHeapIdx = 0u;
                        fallbackMeta[mi].ormHeapIdx = 0u;
                        fallbackMeta[mi].materialFlags = 0u;
                        fallbackMeta[mi].samplerHeapIdx = 0u;
                        fallbackMeta[mi].baseColor[0] = 1.0f;
                        fallbackMeta[mi].baseColor[1] = 1.0f;
                        fallbackMeta[mi].baseColor[2] = 1.0f;
                        fallbackMeta[mi].baseColor[3] = 1.0f;
                        fallbackMeta[mi].uvScaleAndCutoff[0] = 1.0f;
                        fallbackMeta[mi].uvScaleAndCutoff[1] = 1.0f;
                        fallbackMeta[mi].uvScaleAndCutoff[2] = 0.0f;
                        fallbackMeta[mi].uvScaleAndCutoff[3] = 0.0f;
                    }
                    if (useStaticArenaBlas)
                    {
                        fallbackMeta[0].vbArenaKind = 1u;
                        fallbackMeta[0].firstIndex = staticRange.firstIndex;
                        fallbackMeta[0].baseVertex = staticRange.baseVertex;
                    }
                    if (useDynamicSkinnedBlas)
                    {
                        fallbackMeta[3].vbArenaKind = 2u;
                        fallbackMeta[3].firstIndex = (effRiggedIdxCount >= 3u) ? 0u : 0xFFFFFFFFu;
                    }
                    std::memcpy(metaMapped + sliceByteOffset, fallbackMeta, sizeof(fallbackMeta));
                }

                const bool useProvidedMeta = !useStaticArenaBlas &&
                    (dxrScene.instanceMetaGpuVa != 0ULL && dxrScene.instanceCount > 0u);
                metaGpuVa = useProvidedMeta
                    ? dxrScene.instanceMetaGpuVa
                    : (sDxrFallbackMetaUpload->GetGPUVirtualAddress() + sliceByteOffset);
                effectiveInstanceCount = useProvidedMeta ? dxrScene.instanceCount : 4u;
            }

            bindlessPrepareCpu.finish();
            NativeSceneCpuPhaseScope rayCpu(cpuProbe, CpuPhase::DxrRayRecord);
            D3D12_RESOURCE_BARRIER preBarriers[14] = {};
            UINT preCount = 0u;
            appendUniqueTransitionBarrier(
                preBarriers, preCount, 14u, refl12,
                D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            appendUniqueTransitionBarrier(
                preBarriers, preCount, 14u, shadow12,
                D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            if (splitDiffGiActive)
            {
                appendUniqueTransitionBarrier(
                    preBarriers, preCount, 14u, diffGi12,
                    D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            }
            if (!useAsyncCompute)
            {
                appendUniqueTransitionBarrier(
                    preBarriers, preCount, 14u, activeDepthRes,
                    kNativeCutoverDepthSteadyState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                appendUniqueTransitionBarrier(
                    preBarriers, preCount, 14u, activeThinGBufRes,
                    kNativeCutoverSrvSteadyState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                if (restirDiReady && activeVelocityRes)
                {
                    appendUniqueTransitionBarrier(
                        preBarriers, preCount, 14u, activeVelocityRes,
                        kNativeCutoverSrvSteadyState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                }
            }
            if (writeRrGuides)
            {
                appendUniqueTransitionBarrier(
                    preBarriers, preCount, 14u, rrDiffTex,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                appendUniqueTransitionBarrier(
                    preBarriers, preCount, 14u, rrSpecTex,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                appendUniqueTransitionBarrier(
                    preBarriers, preCount, 14u, rrNormTex,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                if (writeRrHitDist)
                {
                    appendUniqueTransitionBarrier(
                        preBarriers, preCount, 14u, rrHitDistTex,
                        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                }
            }
            if (preCount > 0u)
            {
                cmdList4->ResourceBarrier(preCount, preBarriers);
            }

            ID3D12DescriptorHeap* heaps[2] = { dxrScene.srvHeap, dxrScene.samplerHeap };
            cmdList4->SetDescriptorHeaps(2u, heaps);
            cmdList4->SetComputeRootSignature(sDxrBindlessRootSig);
            cmdList4->SetPipelineState(sDxrBindlessCsPso);

            const uint32_t rootConsts[8] = {
                dxrScene.srvFrameDescriptorBase,
                reflSlot,
                shadowSlot,
                kDxrDepthSrvLogicalSlot,
                kDxrThinGBufSrvLogicalSlot,
                effectiveInstanceCount,
                static_cast<uint32_t>(w),
                static_cast<uint32_t>(h)
            };
            cmdList4->SetComputeRoot32BitConstants(0u, 8u, rootConsts, 0u);
            cmdList4->SetComputeRootConstantBufferView(
                1u, sDxrBindlessCbUpload->GetGPUVirtualAddress() + sliceByteOffset);
            cmdList4->SetComputeRootShaderResourceView(2u, tlasRes->GetGPUVirtualAddress());
            cmdList4->SetComputeRootShaderResourceView(3u, metaGpuVa);
            cmdList4->SetComputeRootShaderResourceView(
                4u, useStaticArenaBlas ? activeStaticVb->GetGPUVirtualAddress() : vtxBuf->GetGPUVirtualAddress());
            cmdList4->SetComputeRootShaderResourceView(
                5u, useStaticArenaBlas ? activeStaticIb->GetGPUVirtualAddress() : idxBuf->GetGPUVirtualAddress());
            cmdList4->SetComputeRootShaderResourceView(
                6u, useSkinnedMultiPartBlas
                        ? queriedSkinnedVb->GetGPUVirtualAddress()
                        : (useDynamicSkinnedBlas ? activeSkinnedVb->GetGPUVirtualAddress() : vtxBuf->GetGPUVirtualAddress()));
            cmdList4->SetComputeRootShaderResourceView(
                7u, useSkinnedMultiPartBlas
                        ? queriedRiggedIb->GetGPUVirtualAddress()
                        : ((useDynamicSkinnedBlas && activeRiggedIb && effRiggedIdxCount >= 3u)
                                ? activeRiggedIb->GetGPUVirtualAddress()
                                : idxBuf->GetGPUVirtualAddress()));

            if (dxrTsCanRecord)
            {
                cmdList4->EndQuery(sDxrGpuTimestampRing.queryHeap, D3D12_QUERY_TYPE_TIMESTAMP, dxrTsBase + 2u);
            }
            if (radCacheReady)
            {
                D3D12_RESOURCE_BARRIER rcPre[3] = {};
                rcPre[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                rcPre[0].Transition.pResource = sDxrRadCacheResources.keysBuf;
                rcPre[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                rcPre[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
                rcPre[0].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                rcPre[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                rcPre[1].Transition.pResource = sDxrRadCacheResources.accumBuf;
                rcPre[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                rcPre[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
                rcPre[1].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                rcPre[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                rcPre[2].Transition.pResource = sDxrRadCacheResources.resolvedBuf;
                rcPre[2].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                rcPre[2].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
                rcPre[2].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                cmdList4->ResourceBarrier(3u, rcPre);

                cmdList4->SetPipelineState(sDxrRadCacheResolvePso);
                cmdList4->Dispatch((DxrRadCacheResources::kCapacity + 255u) / 256u, 1u, 1u);

                D3D12_RESOURCE_BARRIER rcMid[3] = {};
                rcMid[0].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                rcMid[0].UAV.pResource = sDxrRadCacheResources.keysBuf;
                rcMid[1].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                rcMid[1].UAV.pResource = sDxrRadCacheResources.accumBuf;
                rcMid[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                rcMid[2].Transition.pResource = sDxrRadCacheResources.resolvedBuf;
                rcMid[2].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                rcMid[2].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                rcMid[2].Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                cmdList4->ResourceBarrier(3u, rcMid);

                dispatchedRadCache = true;
            }
            if (sDxrSerRtPsoActive && sDxrSerRtPso && sDxrSerSbtUpload)
            {
                const D3D12_GPU_VIRTUAL_ADDRESS sbtBase = sDxrSerSbtUpload->GetGPUVirtualAddress();
                D3D12_DISPATCH_RAYS_DESC rayDesc = {};
                rayDesc.RayGenerationShaderRecord.StartAddress = sbtBase + 0ULL;
                rayDesc.RayGenerationShaderRecord.SizeInBytes = D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES;
                rayDesc.MissShaderTable.StartAddress = sbtBase + 64ULL;
                rayDesc.MissShaderTable.SizeInBytes = 64ULL;
                rayDesc.MissShaderTable.StrideInBytes = 64ULL;
                rayDesc.HitGroupTable.StartAddress = sbtBase + 128ULL;
                rayDesc.HitGroupTable.SizeInBytes = 64ULL;
                rayDesc.HitGroupTable.StrideInBytes = 64ULL;
                rayDesc.Width = w;
                rayDesc.Height = h;
                rayDesc.Depth = 1u;
                cmdList4->SetPipelineState1(sDxrSerRtPso);
                cmdList4->DispatchRays(&rayDesc);
            }
            else
            {
                if (dispatchedRadCache)
                {
                    cmdList4->SetPipelineState(sDxrBindlessCsPso);
                }
                cmdList4->Dispatch((w + 7u) / 8u, (h + 7u) / 8u, 1u);
            }

            D3D12_RESOURCE_BARRIER uavBarriers[7] = {};
            UINT uavCount = 2u;
            uavBarriers[0].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
            uavBarriers[0].UAV.pResource = refl12;
            uavBarriers[1].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
            uavBarriers[1].UAV.pResource = shadow12;
            if (splitDiffGiActive)
            {
                uavBarriers[uavCount].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                uavBarriers[uavCount].UAV.pResource = diffGi12;
                ++uavCount;
            }
            if (writeRrGuides)
            {
                uavBarriers[uavCount].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                uavBarriers[uavCount].UAV.pResource = rrDiffTex;
                ++uavCount;
                uavBarriers[uavCount].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                uavBarriers[uavCount].UAV.pResource = rrSpecTex;
                ++uavCount;
                uavBarriers[uavCount].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                uavBarriers[uavCount].UAV.pResource = rrNormTex;
                ++uavCount;
                if (writeRrHitDist)
                {
                    uavBarriers[uavCount].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                    uavBarriers[uavCount].UAV.pResource = rrHitDistTex;
                    ++uavCount;
                }
            }
            cmdList4->ResourceBarrier(uavCount, uavBarriers);
            if (radCacheReady)
            {
                D3D12_RESOURCE_BARRIER rcPost[3] = {};
                rcPost[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                rcPost[0].Transition.pResource = sDxrRadCacheResources.keysBuf;
                rcPost[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                rcPost[0].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                rcPost[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
                rcPost[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                rcPost[1].Transition.pResource = sDxrRadCacheResources.accumBuf;
                rcPost[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                rcPost[1].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                rcPost[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
                rcPost[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                rcPost[2].Transition.pResource = sDxrRadCacheResources.resolvedBuf;
                rcPost[2].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                rcPost[2].Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                rcPost[2].Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
                cmdList4->ResourceBarrier(3u, rcPost);

                static bool sLoggedMultiBounceGiOnce = false;
                if (!sLoggedMultiBounceGiOnce)
                {
                    sLoggedMultiBounceGiOnce = true;
                    LL_INFOS("Firedodo") << "[DxrMultiBounceGi] Active on RTX: res=" << w << "x" << h
                        << " radCacheCells=" << DxrRadCacheResources::kCapacity
                        << " radCacheMB=" << (sDxrRadCacheResources.vramBytes() / (1024ull * 1024ull))
                        << " rrHitDist=" << (writeRrHitDist ? 1u : 0u)
                        << " async=" << (useAsyncCompute ? 1u : 0u) << LL_ENDL;
                }
            }
            if (dxrTsCanRecord)
            {
                cmdList4->EndQuery(sDxrGpuTimestampRing.queryHeap, D3D12_QUERY_TYPE_TIMESTAMP, dxrTsBase + 3u);
                dxrTsRecordedTrace = true;
            }

            if (restirDiReady)
            {
                if (dxrTsCanRecord)
                {
                    cmdList4->EndQuery(sDxrGpuTimestampRing.queryHeap, D3D12_QUERY_TYPE_TIMESTAMP, dxrTsBase + 4u);
                }
                const UINT restirGroupsX = (w + 7u) / 8u;
                const UINT restirGroupsY = (h + 7u) / 8u;

                D3D12_RESOURCE_BARRIER rTempPre[2] = {};
                rTempPre[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                rTempPre[0].Transition.pResource = sDxrRestirDiResources.resHistoryTex;
                rTempPre[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                rTempPre[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
                rTempPre[0].Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                rTempPre[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                rTempPre[1].Transition.pResource = sDxrRestirDiResources.resTempTex;
                rTempPre[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                rTempPre[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
                rTempPre[1].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                cmdList4->ResourceBarrier(2u, rTempPre);

                cmdList4->SetPipelineState(sDxrRestirTemporalPso);
                cmdList4->Dispatch(restirGroupsX, restirGroupsY, 1u);

                D3D12_RESOURCE_BARRIER rSpatPre[3] = {};
                rSpatPre[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                rSpatPre[0].Transition.pResource = sDxrRestirDiResources.resTempTex;
                rSpatPre[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                rSpatPre[0].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                rSpatPre[0].Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                rSpatPre[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                rSpatPre[1].Transition.pResource = sDxrRestirDiResources.resHistoryTex;
                rSpatPre[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                rSpatPre[1].Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                rSpatPre[1].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                rSpatPre[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                rSpatPre[2].Transition.pResource = sDxrRestirDiResources.diRawOutTex;
                rSpatPre[2].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                rSpatPre[2].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
                rSpatPre[2].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                cmdList4->ResourceBarrier(3u, rSpatPre);

                cmdList4->SetPipelineState(sDxrRestirSpatialShadePso);
                cmdList4->Dispatch(restirGroupsX, restirGroupsY, 1u);

                if (runRestirDenoise)
                {
                    D3D12_RESOURCE_BARRIER rDenPre[2] = {};
                    rDenPre[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    rDenPre[0].Transition.pResource = sDxrRestirDiResources.diRawOutTex;
                    rDenPre[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    rDenPre[0].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                    rDenPre[0].Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                    rDenPre[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    rDenPre[1].Transition.pResource = sDxrRestirDiResources.diDenoisedTex;
                    rDenPre[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    rDenPre[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
                    rDenPre[1].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                    cmdList4->ResourceBarrier(2u, rDenPre);

                    cmdList4->SetPipelineState(sDxrRestirDenoisePso);
                    cmdList4->Dispatch(restirGroupsX, restirGroupsY, 1u);

                    D3D12_RESOURCE_BARRIER rPostCommon[4] = {};
                    rPostCommon[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    rPostCommon[0].Transition.pResource = sDxrRestirDiResources.resTempTex;
                    rPostCommon[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    rPostCommon[0].Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                    rPostCommon[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
                    rPostCommon[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    rPostCommon[1].Transition.pResource = sDxrRestirDiResources.resHistoryTex;
                    rPostCommon[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    rPostCommon[1].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                    rPostCommon[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
                    rPostCommon[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    rPostCommon[2].Transition.pResource = sDxrRestirDiResources.diRawOutTex;
                    rPostCommon[2].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    rPostCommon[2].Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                    rPostCommon[2].Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
                    rPostCommon[3].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    rPostCommon[3].Transition.pResource = sDxrRestirDiResources.diDenoisedTex;
                    rPostCommon[3].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    rPostCommon[3].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                    rPostCommon[3].Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
                    cmdList4->ResourceBarrier(4u, rPostCommon);
                    restirPublishedTex = sDxrRestirDiResources.diDenoisedTex;
                }
                else
                {
                    D3D12_RESOURCE_BARRIER rPostCommon[3] = {};
                    rPostCommon[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    rPostCommon[0].Transition.pResource = sDxrRestirDiResources.resTempTex;
                    rPostCommon[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    rPostCommon[0].Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                    rPostCommon[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
                    rPostCommon[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    rPostCommon[1].Transition.pResource = sDxrRestirDiResources.resHistoryTex;
                    rPostCommon[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    rPostCommon[1].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                    rPostCommon[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
                    rPostCommon[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    rPostCommon[2].Transition.pResource = sDxrRestirDiResources.diRawOutTex;
                    rPostCommon[2].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    rPostCommon[2].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                    rPostCommon[2].Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
                    cmdList4->ResourceBarrier(3u, rPostCommon);
                    restirPublishedTex = sDxrRestirDiResources.diRawOutTex;
                }

                if (dxrTsCanRecord)
                {
                    cmdList4->EndQuery(sDxrGpuTimestampRing.queryHeap, D3D12_QUERY_TYPE_TIMESTAMP, dxrTsBase + 5u);
                    dxrTsRecordedRestir = true;
                }
                dispatchedRestirDi = true;
                static bool sLoggedRestirDiActiveOnce = false;
                if (!sLoggedRestirDiActiveOnce)
                {
                    sLoggedRestirDiActiveOnce = true;
                    LL_INFOS("Firedodo") << "[DxrRestirDi] Active on RTX: res=" << w << "x" << h
                        << " lights=" << dxrScene.punctualLightCount
                        << " denoise=" << (runRestirDenoise ? 1u : 0u)
                        << " dlssRr=" << (writeRrGuides ? 1u : 0u)
                        << " async=" << (useAsyncCompute ? 1u : 0u) << LL_ENDL;
                }
            }

            emitReverseTransitionBarriers(cmdList4, preBarriers, preCount);
            dispatchedBindlessCs = true;
        }
    }

    bindlessPrepareCpu.finish();
    if (!dispatchedBindlessCs)
    {
        NativeSceneCpuPhaseScope rayCpu(cpuProbe, CpuPhase::DxrRayRecord);
        D3D12_RESOURCE_BARRIER rtBarriers[2] = {};
        rtBarriers[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        rtBarriers[0].Transition.pResource = refl12;
        rtBarriers[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
        rtBarriers[0].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        rtBarriers[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;

        rtBarriers[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        rtBarriers[1].Transition.pResource = shadow12;
        rtBarriers[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
        rtBarriers[1].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        rtBarriers[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;

        cmdList4->ResourceBarrier(2, rtBarriers);

        D3D12_RESOURCE_BARRIER uavBarriers[2] = {};
        uavBarriers[0].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        uavBarriers[0].UAV.pResource = refl12;
        uavBarriers[1].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        uavBarriers[1].UAV.pResource = shadow12;
        cmdList4->ResourceBarrier(2, uavBarriers);

        rtBarriers[0].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        rtBarriers[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
        rtBarriers[1].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        rtBarriers[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
        cmdList4->ResourceBarrier(2, rtBarriers);
    }

    if (!useAsyncCompute && riggedIbTransitionedForDxr && queriedRiggedIb)
    {
        D3D12_RESOURCE_BARRIER riggedIbToIdx = {};
        riggedIbToIdx.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        riggedIbToIdx.Transition.pResource = queriedRiggedIb;
        riggedIbToIdx.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        riggedIbToIdx.Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        riggedIbToIdx.Transition.StateAfter = D3D12_RESOURCE_STATE_INDEX_BUFFER;
        cmdList4->ResourceBarrier(1u, &riggedIbToIdx);
    }

    auto rollbackCompactionPostbuild = [&]() noexcept
    {
        if (compactionPostbuildRecorded && dxrSlot < DxrBlasCompactionRing::kSlotCount)
        {
            for (std::size_t cacheIdx : sPostbuildEmitCacheIndices)
            {
                if (cacheIdx < sMultiPartStaticBlasCache.size() &&
                    sMultiPartStaticBlasCache[cacheIdx].compactionState == StaticBlasCompactionState::PostbuildEmitted)
                {
                    sMultiPartStaticBlasCache[cacheIdx].compactionState = StaticBlasCompactionState::None;
                }
            }
            sDxrCompactionRing.slots[dxrSlot].items.clear();
            sDxrCompactionRing.slots[dxrSlot].pendingHarvest = false;
        }
    };

    if (dxrTsCanRecord)
    {
        cmdList4->ResolveQueryData(
            sDxrGpuTimestampRing.queryHeap,
            D3D12_QUERY_TYPE_TIMESTAMP,
            dxrTsBase,
            dxrTsRecordedRestir ? 6u : (dxrTsRecordedTrace ? 4u : 2u),
            sDxrGpuTimestampRing.readbackBuf,
            static_cast<UINT64>(dxrTsBase) * sizeof(UINT64));
    }

    NativeSceneCpuPhaseScope closeCpu(cpuProbe, CpuPhase::DxrClose);
    const HRESULT closeHr = cmdList4->Close();
    if (useAsyncCompute)
    {
        sAsyncDxrCompute.cmdListOpen = false;
    }
    if (FAILED(closeHr))
    {
        rollbackCompactionPostbuild();
        rollbackPendingCompactions();
        mDXRActive = false;
        return false;
    }

    closeCpu.finish();
    NativeSceneCpuPhaseScope submitCpu(cpuProbe, CpuPhase::DxrSubmit);
    UINT64 dxrSigVal = 0u;
    bool reflectionFenced = false;
    bool deferredDirectWait = false;
    if (useAsyncCompute)
    {
        D3D12_RESOURCE_BARRIER directPreBarriers[4] = {};
        UINT directPreCount = 0u;
        if (dispatchedBindlessCs && activeDepthRes)
        {
            appendUniqueTransitionBarrier(
                directPreBarriers, directPreCount, 4u, activeDepthRes,
                kNativeCutoverDepthSteadyState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        }
        if (dispatchedBindlessCs && activeThinGBufRes)
        {
            appendUniqueTransitionBarrier(
                directPreBarriers, directPreCount, 4u, activeThinGBufRes,
                kNativeCutoverSrvSteadyState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        }
        if (dispatchedRestirDi && activeVelocityRes)
        {
            appendUniqueTransitionBarrier(
                directPreBarriers, directPreCount, 4u, activeVelocityRes,
                kNativeCutoverSrvSteadyState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        }
        if (needRiggedIbTransition && queriedRiggedIb)
        {
            appendUniqueTransitionBarrier(
                directPreBarriers, directPreCount, 4u, queriedRiggedIb,
                D3D12_RESOURCE_STATE_INDEX_BUFFER, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        }

        bool directPreSubmitted = false;
        if (directPreCount > 0u)
        {
            if (FAILED(directCmdList4->Reset(alloc, nullptr)))
            {
                rollbackCompactionPostbuild();
                rollbackPendingCompactions();
                mDXRActive = false;
                return false;
            }
            directCmdList4->ResourceBarrier(directPreCount, directPreBarriers);
            if (FAILED(directCmdList4->Close()))
            {
                rollbackCompactionPostbuild();
                rollbackPendingCompactions();
                mDXRActive = false;
                return false;
            }
            ID3D12CommandList* preLists[] = { directCmdList4 };
            directQueue->ExecuteCommandLists(1u, preLists);
            directPreSubmitted = true;
        }

        const bool isHeadless = tActiveBridgeRenderPacket ? tActiveBridgeRenderPacket->camera.headlessClient : gHeadlessClient;
        const bool isSnap = tActiveBridgeRenderPacket ? tActiveBridgeRenderPacket->camera.snapshot : gSnapshot;
        const bool isCubeSnap = tActiveBridgeRenderPacket ? tActiveBridgeRenderPacket->camera.cubeSnapshot : gCubeSnapshot;
        const bool canDeferDirectWait =
            sAllowDeferredAsyncDxrWait &&
            !isHeadless &&
            !isSnap &&
            !isCubeSnap &&
            (directQueue != nullptr) &&
            (bridgeFence != nullptr);

        const U64 waitWorldFence = ++mD3D12FenceValue;
        const bool worldSignaled = SUCCEEDED(directQueue->Signal(bridgeFence, waitWorldFence));
        const bool asyncWaited = worldSignaled && SUCCEEDED(sAsyncDxrCompute.queue->Wait(bridgeFence, waitWorldFence));
        bool asyncSignaled = false;
        bool directWaited = false;
        if (asyncWaited)
        {
            ID3D12CommandList* asyncLists[] = { sAsyncDxrCompute.cmdList4 };
            sAsyncDxrCompute.queue->ExecuteCommandLists(1u, asyncLists);
            dxrSigVal = ++sAsyncDxrCompute.fenceValue;
            sAsyncDxrCompute.slotFenceValues[dxrSlot] = dxrSigVal;
            asyncSignaled = SUCCEEDED(sAsyncDxrCompute.queue->Signal(sAsyncDxrCompute.fence, dxrSigVal));
            if (asyncSignaled && canDeferDirectWait)
            {
                deferredDirectWait = true;
            }
            else
            {
                directWaited = asyncSignaled && SUCCEEDED(directQueue->Wait(sAsyncDxrCompute.fence, dxrSigVal));
            }
        }
        submitCpu.finish();

        if (deferredDirectWait)
        {
            sPendingAsyncDxrComputeSync = {};
            sPendingAsyncDxrComputeSync.active = true;
            sPendingAsyncDxrComputeSync.directQueue = directQueue;
            sPendingAsyncDxrComputeSync.directCmdList4 = directCmdList4;
            sPendingAsyncDxrComputeSync.alloc = alloc;
            sPendingAsyncDxrComputeSync.deviceVoid = mD3D12Device;
            sPendingAsyncDxrComputeSync.queueVoid = mD3D12Queue;
            sPendingAsyncDxrComputeSync.fenceVoid = mD3D12Fence;
            sPendingAsyncDxrComputeSync.fenceEventVoid = mD3D12FenceEvent;
            sPendingAsyncDxrComputeSync.fenceValuePtr = &mD3D12FenceValue;
            sPendingAsyncDxrComputeSync.presentFenceVoid = mD3D12PresentFence;
            sPendingAsyncDxrComputeSync.presentFenceEventVoid = mD3D12PresentFenceEvent;
            sPendingAsyncDxrComputeSync.presentFenceValuePtr = &mD3D12PresentFenceValue;
            sPendingAsyncDxrComputeSync.presentCountPtr = &mD3D12PresentCount;
            sPendingAsyncDxrComputeSync.dxrUsedAuxAlloc = dxrUsedAuxAlloc;
            sPendingAsyncDxrComputeSync.dxrAllocSlotIdx = dxrAllocSlotIdx;
            sPendingAsyncDxrComputeSync.dxrSigVal = dxrSigVal;
            sPendingAsyncDxrComputeSync.dxrSlot = dxrSlot;
            sPendingAsyncDxrComputeSync.directPreCount = std::min<UINT>(directPreCount, 4u);
            for (UINT bi = 0u; bi < sPendingAsyncDxrComputeSync.directPreCount; ++bi)
            {
                sPendingAsyncDxrComputeSync.directPreBarriers[bi] = directPreBarriers[bi];
            }
            sPendingAsyncDxrComputeSync.directPreSubmitted = directPreSubmitted;
            sPendingAsyncDxrComputeSync.useStaticArenaBlas = useStaticArenaBlas;
            sPendingAsyncDxrComputeSync.isMultiPartStatic = isMultiPartStatic;
            sPendingAsyncDxrComputeSync.useSkinnedMultiPartBlas = useSkinnedMultiPartBlas;
            sPendingAsyncDxrComputeSync.staticCandidate = staticCandidate;
            sPendingAsyncDxrComputeSync.activeStaticCacheIndices = activeStaticCacheIndices;
            sPendingAsyncDxrComputeSync.skinnedCacheIndices = skinnedCacheIndices;
            sPendingAsyncDxrComputeSync.outReflectionSubmission = &mNativeRrReflectionSubmission;
            sPendingAsyncDxrComputeSync.outDxrActive = &mDXRActive;
            reflectionFenced = true;
        }
        else
        {
            if (directPreSubmitted)
            {
                if (SUCCEEDED(directCmdList4->Reset(alloc, nullptr)))
                {
                    emitReverseTransitionBarriers(directCmdList4, directPreBarriers, directPreCount);
                    if (SUCCEEDED(directCmdList4->Close()))
                    {
                        ID3D12CommandList* postLists[] = { directCmdList4 };
                        directQueue->ExecuteCommandLists(1u, postLists);
                    }
                }
            }

            NativeSceneCpuPhaseScope signalCpu(cpuProbe, CpuPhase::DxrSignal);
            const bool bridgeSignaled = recordRtxPresentFrameCommandAllocatorFence(
                dxrUsedAuxAlloc, dxrAllocSlotIdx, mD3D12Queue, mD3D12Fence, mD3D12FenceValue);
            reflectionFenced = bridgeSignaled && asyncSignaled && directWaited;
            signalCpu.finish();
        }
    }
    else
    {
        ID3D12CommandList* lists[] = { cmdList4 };
        directQueue->ExecuteCommandLists(1, lists);
        submitCpu.finish();
        if (dxrUsedAuxAlloc && blasBuildsRecordedThisCmd > 16u)
        {
            const S32 auxIdx = (dxrAllocSlotIdx >= 0) ? (dxrAllocSlotIdx % kD3D12AuxAllocatorRingSize) : 0;
            sDxrAuxAllocatorBloated[auxIdx] = true;
        }
        NativeSceneCpuPhaseScope signalCpu(cpuProbe, CpuPhase::DxrSignal);
        reflectionFenced = recordRtxPresentFrameCommandAllocatorFence(
            dxrUsedAuxAlloc, dxrAllocSlotIdx, mD3D12Queue, mD3D12Fence, mD3D12FenceValue);
        signalCpu.finish();
    }
    NativeSceneCpuPhaseScope commitCpu(cpuProbe, CpuPhase::DxrCommit);
    if (dxrTsCanRecord && reflectionFenced)
    {
        if (useAsyncCompute && sAsyncDxrCompute.queue && sAsyncDxrCompute.fence && dxrSigVal > 0u)
        {
            sDxrGpuTimestampRing.commitSlot(
                dxrSlot, sAsyncDxrCompute.queue, sAsyncDxrCompute.fence, dxrSigVal, true,
                dxrTsRecordedTrace, dxrTsRecordedRestir);
        }
        else if (!useAsyncCompute && directQueue && bridgeFence && mD3D12FenceValue > 0u)
        {
            sDxrGpuTimestampRing.commitSlot(
                dxrSlot, directQueue, bridgeFence, mD3D12FenceValue, false,
                dxrTsRecordedTrace, dxrTsRecordedRestir);
        }
    }
    sDXRInstanceSliceFences[sDXRInstanceSliceSlot] = mD3D12FenceValue;
    if (isMultiPartStatic && useStaticArenaBlas)
    {
        std::uint32_t activeOmmBlasCount = 0u;
        for (std::size_t idx : activeStaticCacheIndices)
        {
            sMultiPartStaticBlasCache[idx].lastSubmittedFence = mD3D12FenceValue;
            sMultiPartStaticBlasCache[idx].lastAsyncDxrFence = useAsyncCompute ? dxrSigVal : 0u;
            if (reflectionFenced)
            {
                sMultiPartStaticBlasCache[idx].built = true;
                if (sMultiPartStaticBlasCache[idx].hasOmm)
                {
                    sMultiPartStaticBlasCache[idx].ommBuilt = true;
                }
            }
            if (sMultiPartStaticBlasCache[idx].hasOmm && sMultiPartStaticBlasCache[idx].ommAlloc.valid())
            {
                ++activeOmmBlasCount;
            }
        }
        firedodoSetDxrOmmRuntimeTelemetry(
            sDxrSm69OmmPsoActive,
            ommEnabledThisFrame,
            activeOmmBlasCount,
            sStaticOmmSlabPool.totalUsedBytes(),
            sDxrSerActuallyReorders,
            sDxrSerRtPsoActive);
        if (reflectionFenced &&
            sCachedMultiPartStaticSnap.snapshotEpoch != 0u &&
            sCachedMultiPartStaticSnap.cacheIndices.size() == activeStaticCacheIndices.size())
        {
            sCachedMultiPartStaticSnap.allBuiltConfirmed = true;
            sCachedMultiPartStaticSnap.blasCacheMutationEpoch = sMultiPartBlasCacheMutationEpoch;
        }
    }
    else if (useStaticArenaBlas)
    {
        sStaticArenaBlasHistory.noteExecuted(staticCandidate, mD3D12FenceValue, reflectionFenced);
    }
    if (useSkinnedMultiPartBlas)
    {
        for (std::size_t idx : skinnedCacheIndices)
        {
            auto& entry = sDynamicSkinnedSliceBlasCache[idx];
            entry.lastSubmittedFence = mD3D12FenceValue;
            entry.lastAsyncDxrFence = useAsyncCompute ? dxrSigVal : 0u;
            entry.built = reflectionFenced;
            if (reflectionFenced && entry.pendingPoseHash != 0u)
            {
                entry.poseHash = entry.pendingPoseHash;
            }
        }
    }
    if (compactionPostbuildRecorded && reflectionFenced && dxrSlot < DxrBlasCompactionRing::kSlotCount)
    {
        sDxrCompactionRing.slots[dxrSlot].bridgeFence = mD3D12FenceValue;
        sDxrCompactionRing.slots[dxrSlot].asyncDxrFence = useAsyncCompute ? dxrSigVal : 0u;
        sDxrCompactionRing.slots[dxrSlot].pendingHarvest = true;
    }
    else if (compactionPostbuildRecorded)
    {
        rollbackCompactionPostbuild();
    }
    if (!pendingCompactions.empty() && reflectionFenced)
    {
        sDxrLastCompactedCount = static_cast<std::uint32_t>(pendingCompactions.size());
        sDxrTotalCompactionsCompleted += sDxrLastCompactedCount;
        for (auto& comp : pendingCompactions)
        {
            if (comp.oldAlloc.byteSize > comp.newAlloc.byteSize)
            {
                sDxrTotalCompactionBytesSaved += (comp.oldAlloc.byteSize - comp.newAlloc.byteSize);
            }
            if (deferredDirectWait)
            {
                sPendingAsyncDxrComputeSync.pendingCompactionOldAllocs.push_back(comp.oldAlloc);
            }
            else
            {
                (void)sStaticBlasSlabPool.freeAllocation(
                    comp.oldAlloc,
                    mD3D12FenceValue,
                    true,
                    completedBridgeFence,
                    mD3D12Device, mD3D12Queue,
                    mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                    mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                    mD3D12PresentCount,
                    "dxr-blas-compact-retire",
                    useAsyncCompute ? dxrSigVal : 0u);
            }
        }
    }
    else if (!pendingCompactions.empty())
    {
        rollbackPendingCompactions();
    }
    if (useCombinedMultiPartTlas && reflectionFenced)
    {
        if (useCachedStaticFastPath)
        {
            sLastBuiltStaticSnapEpoch = sCachedMultiPartStaticSnap.snapshotEpoch;
            sLastBuiltStaticBlasMutationEpoch = sCachedMultiPartStaticSnap.blasCacheMutationEpoch;
            sLastBuiltStaticSnapPartCount = activeStaticPartCount;
            sLastBuiltSkinnedBlasAddrs = std::move(curSkinnedBlasAddrs);
            sLastBuiltMultiPartBlasAddrs.clear();
        }
        else
        {
            sLastBuiltMultiPartBlasAddrs = std::move(multiPartBlasAddrs);
            if (sCachedMultiPartStaticSnap.snapshotEpoch != 0u &&
                activeStaticPartCount > 0u &&
                sCachedMultiPartStaticSnap.admittedParts.size() == activeStaticPartCount)
            {
                sLastBuiltStaticSnapEpoch = sCachedMultiPartStaticSnap.snapshotEpoch;
                sLastBuiltStaticBlasMutationEpoch = sCachedMultiPartStaticSnap.blasCacheMutationEpoch;
                sLastBuiltStaticSnapPartCount = activeStaticPartCount;
                sLastBuiltSkinnedBlasAddrs = std::move(curSkinnedBlasAddrs);
            }
            else
            {
                sLastBuiltStaticSnapEpoch = 0u;
                sLastBuiltStaticBlasMutationEpoch = 0u;
                sLastBuiltStaticSnapPartCount = 0u;
                sLastBuiltSkinnedBlasAddrs.clear();
            }
        }
    }
    else
    {
        sLastBuiltMultiPartBlasAddrs.clear();
        sLastBuiltStaticSnapEpoch = 0u;
        sLastBuiltStaticBlasMutationEpoch = 0u;
        sLastBuiltStaticSnapPartCount = 0u;
        sLastBuiltSkinnedBlasAddrs.clear();
    }
    if (!reflectionFenced)
    {
        sLastBuiltMultiPartBlasAddrs.clear();
        sLastBuiltStaticSnapEpoch = 0u;
        sLastBuiltStaticBlasMutationEpoch = 0u;
        sLastBuiltStaticSnapPartCount = 0u;
        sLastBuiltSkinnedBlasAddrs.clear();
        sLastBuiltTLASBuffer = nullptr;
        sLastBuiltTLASInstanceCount = 0u;
        sConsecutiveTlasUpdates = 0u;
        sHasLastTlasBuildCamPos = false;
        sLastBuiltTLASSlot0BLASAddress = 0u;
        sLastBuiltTLASSlot3BLASAddress = 0u;
        sLastBuiltTLASSkinnedTriVerts = 0u;
        mDXRActive = false;
        return false;
    }
    sLastBuiltTLASBuffer = tlasRes;
    sLastBuiltTLASInstanceCount = mInstanceCount;
    sConsecutiveTlasUpdates = canUpdateTLASInPlace ? (sConsecutiveTlasUpdates + 1u) : 0u;
    if (!canUpdateTLASInPlace || !sHasLastTlasBuildCamPos)
    {
        sLastTlasBuildCamPos = pack.mCameraPosition;
        sHasLastTlasBuildCamPos = true;
    }
    sLastBuiltTLASSlot0BLASAddress = desiredSlot0BlasAddr;
    sLastBuiltTLASSlot3BLASAddress = desiredSlot3BlasAddr;
    sLastBuiltTLASSkinnedTriVerts = desiredSlot3TriVerts;
    if (!deferredDirectWait)
    {
        publishClosedRtxPresentFrameCommandAllocator(alloc, dxrUsedAuxAlloc, dxrAllocSlotIdx);
    }
    // The non-bindless fallback does not write the reflection target.
    if (dispatchedBindlessCs && reflectionFenced && nativeGBuf.valid &&
        activeDepthRes == nativeGBuf.depthRes && activeThinGBufRes == nativeGBuf.normalRoughnessRes)
    {
        mNativeRrReflectionSubmission = nativeGBuf.guideSubmission;
    }
    if (dispatchedBindlessCs)
    {
        sDxrSessionInitFailed.store(false, std::memory_order_release);
    }
    sLastDxrDiffuseGiRes.store(
        (dispatchedBindlessCs && reflectionFenced && indirectBounceActive && diffGi12 != nullptr) ? diffGi12 : nullptr,
        std::memory_order_release);
    if (dispatchedRestirDi && reflectionFenced && restirPublishedTex != nullptr)
    {
        sDxrRestirDiResources.historyValid = true;
        sDxrRestirDiResources.lastCamPos[0] = restirCamPosThisFrame[0];
        sDxrRestirDiResources.lastCamPos[1] = restirCamPosThisFrame[1];
        sDxrRestirDiResources.lastCamPos[2] = restirCamPosThisFrame[2];
        sDxrRestirDiResources.hasLastCamPos = true;
        sLastDxrRestirDiRes.store(restirPublishedTex, std::memory_order_release);
    }
    else
    {
        sDxrRestirDiResources.historyValid = false;
        sLastDxrRestirDiRes.store(nullptr, std::memory_order_release);
    }
    if (dispatchedRadCache && reflectionFenced)
    {
        sDxrRadCacheResources.historyValid = true;
        sDxrRadCacheResources.lastCamPos[0] = restirCamPosThisFrame[0];
        sDxrRadCacheResources.lastCamPos[1] = restirCamPosThisFrame[1];
        sDxrRadCacheResources.lastCamPos[2] = restirCamPosThisFrame[2];
        sDxrRadCacheResources.hasLastCamPos = true;
    }
    else
    {
        sDxrRadCacheResources.historyValid = false;
    }

    commitCpu.finish();
    static const bool traceStaticGeometry = [] {
        const auto* value = std::getenv("FIREDODO_D3D12_DXR_GEOMETRY_TEST");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    NativeSceneCpuPhaseScope logCpu(traceStaticGeometry ? cpuProbe : nullptr, CpuPhase::DxrLog);
    if (traceStaticGeometry && (useSkinnedMultiPartBlas || skinnedRetiredCount > 0u))
    {
        std::uint64_t skinnedTotalVerts = 0u;
        if (useSkinnedMultiPartBlas)
        {
            for (const auto& part : skinnedParts)
            {
                skinnedTotalVerts += part.range.vertexCount;
            }
        }
        LL_INFOS("Firedodo") << "[FiredodoSkinnedDxrSubmit] active=" << (useSkinnedMultiPartBlas ? 1u : 0u)
            << " slices=" << activeSkinnedPartCount
            << " vertices=" << skinnedTotalVerts
            << " rebuilt=" << skinnedRebuiltCount
            << " refitted=" << skinnedRefittedCount
            << " reused=" << skinnedReusedCount
            << " retired=" << skinnedRetiredCount << LL_ENDL;
    }
    if (traceStaticGeometry)
    {
        // Observe the actual submitted path after the bridge fence was signaled.
        LL_INFOS("Firedodo") << "[FiredodoStaticDxrSubmit] static=" << useStaticArenaBlas
            << " built=" << needsStaticBuild << " dispatched=" << dispatchedBindlessCs
            << " tlasUpdated=" << canUpdateTLASInPlace
            << " revision=" << dxrScene.staticContentRevision
            << " vertices=" << staticVerts << " indices=" << staticIndices
            << " vb=" << (useStaticArenaBlas && activeStaticVb ? activeStaticVb->GetGPUVirtualAddress() : 0u)
            << " ib=" << (useStaticArenaBlas && activeStaticIb ? activeStaticIb->GetGPUVirtualAddress() : 0u)
            << " blas=" << (useStaticArenaBlas ? desiredSlot0BlasAddr : 0u)
            << " bridgeFence=" << mD3D12FenceValue << " completedBefore=" << completedBridgeFence << LL_ENDL;
        if (useStaticArenaBlas && activeStaticVb && activeStaticIb)
        {
            const auto geom = describeStaticArenaTriangles(
                *activeStaticVb, *activeStaticIb, staticRange);
            LL_INFOS("Firedodo") << "[FiredodoStaticDxrRange] serial=" << dxrScene.staticWorldSerial
                << " worldFence=" << dxrScene.staticWorldFence
                << " firstIndex=" << staticRange.firstIndex << " baseVertex=" << staticRange.baseVertex
                << " vertexAddress=" << geom.Triangles.VertexBuffer.StartAddress
                << " indexAddress=" << geom.Triangles.IndexBuffer
                << " stride=" << geom.Triangles.VertexBuffer.StrideInBytes << LL_ENDL;
        }
    }

    logCpu.finish();
    // R78 (D3): The non-bindless fallback does not trace rays or write the reflection target;
    // do not report mDXRActive=true or return true when bindless CS did not dispatch.
    if (!dispatchedBindlessCs)
    {
        mDXRActive = false;
        return false;
    }
    mRaysDispatchedCount += static_cast<U64>(w) * static_cast<U64>(h) *
        (1ULL +
         (replaceShadowsActive ? 1ULL : 0ULL) +
         (indirectBounceActive ? 2ULL : 0ULL) +
         (dispatchedRestirDi ? 2ULL : 0ULL));
    mDXRActive = true;
    return true;
}

ID3D12Resource* firedodoGetLastDxrRestirDiResource() noexcept
{
    return sLastDxrRestirDiRes.load(std::memory_order_acquire);
}

ID3D12Resource* firedodoGetLastDxrDiffuseGiResource() noexcept
{
    return sLastDxrDiffuseGiRes.load(std::memory_order_acquire);
}

void firedodoQueryLastDxrGpuTimesMs(double* outAsMs, double* outTraceMs, double* outRestirMs) noexcept
{
    if (outAsMs)
    {
        *outAsMs = DxrGpuTimestampRing::bitsToDouble(
            sDxrGpuTimestampRing.lastAsMsBits.load(std::memory_order_relaxed));
    }
    if (outTraceMs)
    {
        *outTraceMs = DxrGpuTimestampRing::bitsToDouble(
            sDxrGpuTimestampRing.lastTraceMsBits.load(std::memory_order_relaxed));
    }
    if (outRestirMs)
    {
        *outRestirMs = DxrGpuTimestampRing::bitsToDouble(
            sDxrGpuTimestampRing.lastRestirMsBits.load(std::memory_order_relaxed));
    }
}
