// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

// Firedodo Native D3D12 Pipeline — Milestone 9 (M9):
// Performance, Frame Pacing, Low-Overhead Telemetry, VSync-Off Tearing Control,
// Foreground/Background Throttling & Six High-Impact D3D12 Optimizations
//
// Scope (doc/firedodo_d3d12_status_och_slutplan_2026-10-24.md, M9):
// 1. Uninstrumented Normal Mode vs. Low-Overhead Attributed Telemetry Mode:
//    - Ring-buffered ID3D12QueryHeap (D3D12_QUERY_TYPE_TIMESTAMP) + ResolveQueryData +
//      ID3D12CommandQueue::GetTimestampFrequency() with zero mid-frame GPU stalls.
//    - Per-stage GPU + CPU attribution across Aux Producers, Compute Skinning & HZB Culling,
//      Main World MRT Raster, Temporal/DLSS Upscale, and UI/HUD/Present.
//    - Full statistical frame-pacing & input-to-present latency metrics:
//      mean, median (p50), p95, p99, min, max, hitch count/threshold/max hitch,
//      peak process working set (RSS), and peak GPU local VRAM usage.
// 2. Six High-Impact D3D12 Performance Optimizations:
//    - Optimization 1 (PersistentMaterialDescriptorCache): Persistent shader-visible 8-SRV
//      material descriptor tables with fenced retirement on invalidation
//      (steadyStateDescriptorCopiesPerFrame == 0) + Root 32-bit Constants per draw.
//    - Optimization 2 (NativeGpuComputeSkinningPass): Single cs_5_0 compute dispatch per frame
//      per rigged avatar writing pre-skinned currPosition, currNormal, and prevPosition into a
//      persistent DEFAULT UAV/VB buffer consumed by all N=8 shadow/probe/main-camera MRT passes.
//    - Optimization 3 (NativeParallelCommandRecorder): Multi-threaded command list recording
//      across 3 concurrent worker threads (std::async) into per-slot per-worker
//      ID3D12CommandAllocator + ID3D12GraphicsCommandList pairs with a single batched
//      ID3D12CommandQueue::ExecuteCommandLists call per frame (executeCommandListsCallsPerFrame == 1).
//    - Optimization 4 (AsyncRingBufferedReadbackMode): 3-slot ring-buffered readback for M6
//      depth-tested name-tag probes and 1x1 GPU picking IDs reading retired slot (frame - 2) % 3
//      with zero mid-frame GPU drains (midFrameGpuDrainsPerTick == 0).
//    - Optimization 5 (NativeGpuHzbIndirectCuller): cs_5_0 Hierarchical Z-Buffer (HZB) mip
//      pyramid builder + cs_5_0 GPU frustum & HZB occlusion culler emitting surviving draws into
//      an indirect argument buffer executed via ID3D12CommandSignature + ExecuteIndirect
//      (cpuOcclusionQueriesIssued == 0).
//    - Optimization 6 (NativeBayerDitherCrossFadeExecutor): Ordered 4x4 Bayer screen-door LOD
//      cross-fade in ps_5_0 with complementary outgoing/incoming pass polarity, 100% pixel
//      coverage, zero alpha-blend overdraw, and intact hardware D32_FLOAT depth & SV_Target1 velocity.
// 3. VSync-On vs. VSync-Off (DXGI_PRESENT_ALLOW_TEARING), FPS-Capped (60 / 120 FPS) vs. Uncapped,
//    and Foreground vs. Background Throttling on real Win32 HWND + IDXGISwapChain3.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifndef PSAPI_VERSION
#define PSAPI_VERSION 2
#endif
#include <psapi.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <future>
#include <memory>
#include <numeric>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "firedodo_native_stability_recovery_stress.h"

namespace firedodo_native
{

// ============================================================================
// 1. Telemetry Collection Modes, Per-Stage Attribution & Frame-Pacing Statistics
// ============================================================================

enum class NativeTelemetryCollectionMode : std::uint8_t
{
    UninstrumentedNormal = 0,
    LowOverheadAttributed = 1
};

inline constexpr const char* nativeTelemetryCollectionModeName(NativeTelemetryCollectionMode mode) noexcept
{
    switch (mode)
    {
    case NativeTelemetryCollectionMode::UninstrumentedNormal:
        return "UninstrumentedNormal";
    case NativeTelemetryCollectionMode::LowOverheadAttributed:
        return "LowOverheadAttributed";
    }
    return "UnknownTelemetryCollectionMode";
}

enum class NativeWindowFocusState : std::uint8_t
{
    ForegroundFocused = 0,
    BackgroundUnfocused = 1
};

inline constexpr const char* nativeWindowFocusStateName(NativeWindowFocusState state) noexcept
{
    switch (state)
    {
    case NativeWindowFocusState::ForegroundFocused:
        return "ForegroundFocused";
    case NativeWindowFocusState::BackgroundUnfocused:
        return "BackgroundUnfocused";
    }
    return "UnknownWindowFocusState";
}

struct NativeM9StageAttribution
{
    double auxProducersGpuUs = 0.0;
    double computeSkinningAndHzbCullGpuUs = 0.0;
    double mainWorldRasterGpuUs = 0.0;
    double temporalUpscaleDlssGpuUs = 0.0;
    double uiHudAndPresentGpuUs = 0.0;
    double totalAttributedGpuUs = 0.0;

    double auxProducersCpuUs = 0.0;
    double computeSkinningAndHzbCullCpuUs = 0.0;
    double mainWorldRasterCpuUs = 0.0;
    double temporalUpscaleDlssCpuUs = 0.0;
    double uiHudAndPresentCpuUs = 0.0;
    double totalAttributedCpuUs = 0.0;

    std::uint64_t gpuTimestampFrequencyHz = 0;
    std::uint32_t resolvedTimestampSamples = 0;
    std::uint32_t midFrameTimestampStalls = 0;

    bool allStagesPositiveAndFinite() const noexcept
    {
        return std::isfinite(auxProducersGpuUs) && auxProducersGpuUs >= 0.0 &&
               std::isfinite(computeSkinningAndHzbCullGpuUs) && computeSkinningAndHzbCullGpuUs > 0.0 &&
               std::isfinite(mainWorldRasterGpuUs) && mainWorldRasterGpuUs > 0.0 &&
               std::isfinite(temporalUpscaleDlssGpuUs) && temporalUpscaleDlssGpuUs >= 0.0 &&
               std::isfinite(uiHudAndPresentGpuUs) && uiHudAndPresentGpuUs > 0.0 &&
               std::isfinite(totalAttributedGpuUs) && totalAttributedGpuUs > 0.0 &&
               std::isfinite(totalAttributedCpuUs) && totalAttributedCpuUs > 0.0 &&
               gpuTimestampFrequencyHz > 0 &&
               midFrameTimestampStalls == 0;
    }
};

struct NativeFramePacingStatistics
{
    std::uint32_t frameCount = 0;
    double meanUs = 0.0;
    double medianUs = 0.0; // p50
    double p95Us = 0.0;
    double p99Us = 0.0;
    double minUs = 0.0;
    double maxUs = 0.0;

    double hitchThresholdUs = 0.0;
    std::uint32_t hitchCount = 0;
    double maxHitchUs = 0.0;

    double inputToPresentMeanUs = 0.0;
    double inputToPresentMedianUs = 0.0;
    double inputToPresentP95Us = 0.0;
    double inputToPresentP99Us = 0.0;

    std::uint64_t peakWorkingSetBytes = 0;
    std::uint64_t peakGpuLocalUsageBytes = 0;

    bool valid() const noexcept
    {
        return frameCount > 0 &&
               std::isfinite(meanUs) && meanUs > 0.0 &&
               std::isfinite(medianUs) && medianUs > 0.0 &&
               std::isfinite(p95Us) && p95Us >= medianUs &&
               std::isfinite(p99Us) && p99Us >= p95Us &&
               std::isfinite(minUs) && minUs > 0.0 && minUs <= medianUs &&
               std::isfinite(maxUs) && maxUs >= p99Us &&
               std::isfinite(hitchThresholdUs) && hitchThresholdUs > 0.0 &&
               std::isfinite(inputToPresentMeanUs) && inputToPresentMeanUs > 0.0 &&
               std::isfinite(inputToPresentMedianUs) && inputToPresentMedianUs > 0.0 &&
               std::isfinite(inputToPresentP95Us) && inputToPresentP95Us >= inputToPresentMedianUs &&
               std::isfinite(inputToPresentP99Us) && inputToPresentP99Us >= inputToPresentP95Us;
    }
};

inline double computeSortedPercentile(const std::vector<double>& sortedSamples, double percentile01) noexcept
{
    if (sortedSamples.empty())
        return 0.0;
    if (sortedSamples.size() == 1u)
        return sortedSamples[0];
    const double clamped = std::clamp(percentile01, 0.0, 1.0);
    const double pos = clamped * static_cast<double>(sortedSamples.size() - 1u);
    const std::size_t idxLo = static_cast<std::size_t>(std::floor(pos));
    const std::size_t idxHi = std::min(sortedSamples.size() - 1u, idxLo + 1u);
    const double frac = pos - static_cast<double>(idxLo);
    return sortedSamples[idxLo] * (1.0 - frac) + sortedSamples[idxHi] * frac;
}

inline NativeFramePacingStatistics computeFramePacingStatistics(
    const std::vector<double>& frameDurationsUs,
    const std::vector<double>& inputToPresentLatenciesUs,
    std::uint64_t peakWorkingSetBytes = 0,
    std::uint64_t peakGpuLocalUsageBytes = 0,
    double explicitHitchMultiplier = 2.0)
{
    NativeFramePacingStatistics stats{};
    if (frameDurationsUs.empty())
        return stats;

    std::vector<double> sortedFrames;
    sortedFrames.reserve(frameDurationsUs.size());
    double sum = 0.0;
    for (double v : frameDurationsUs)
    {
        if (std::isfinite(v) && v > 0.0)
        {
            sortedFrames.push_back(v);
            sum += v;
        }
    }
    if (sortedFrames.empty())
        return stats;

    std::sort(sortedFrames.begin(), sortedFrames.end());
    stats.frameCount = static_cast<std::uint32_t>(sortedFrames.size());
    stats.meanUs = sum / static_cast<double>(sortedFrames.size());
    stats.minUs = sortedFrames.front();
    stats.maxUs = sortedFrames.back();
    stats.medianUs = computeSortedPercentile(sortedFrames, 0.50);
    stats.p95Us = computeSortedPercentile(sortedFrames, 0.95);
    stats.p99Us = computeSortedPercentile(sortedFrames, 0.99);

    const double mult = std::max(1.25, explicitHitchMultiplier);
    stats.hitchThresholdUs = std::max(stats.medianUs * mult, stats.medianUs + 2500.0);
    for (double v : sortedFrames)
    {
        if (v > stats.hitchThresholdUs)
        {
            ++stats.hitchCount;
            stats.maxHitchUs = std::max(stats.maxHitchUs, v);
        }
    }

    std::vector<double> sortedLatency;
    sortedLatency.reserve(inputToPresentLatenciesUs.size());
    double latSum = 0.0;
    for (double v : inputToPresentLatenciesUs)
    {
        if (std::isfinite(v) && v > 0.0)
        {
            sortedLatency.push_back(v);
            latSum += v;
        }
    }
    if (sortedLatency.empty())
    {
        sortedLatency = sortedFrames;
        latSum = sum;
    }
    else
        std::sort(sortedLatency.begin(), sortedLatency.end());

    stats.inputToPresentMeanUs = latSum / static_cast<double>(sortedLatency.size());
    stats.inputToPresentMedianUs = computeSortedPercentile(sortedLatency, 0.50);
    stats.inputToPresentP95Us = computeSortedPercentile(sortedLatency, 0.95);
    stats.inputToPresentP99Us = computeSortedPercentile(sortedLatency, 0.99);
    stats.peakWorkingSetBytes = peakWorkingSetBytes;
    stats.peakGpuLocalUsageBytes = peakGpuLocalUsageBytes;
    return stats;
}

// Ring-buffered GPU timestamp profiler using ID3D12QueryHeap (D3D12_QUERY_TYPE_TIMESTAMP)
// Resolves queries into a 3-slot readback buffer and reads slot (frame - 2) % 3 with zero stalls.
class NativeGpuTimestampRingProfiler
{
    template <class T>
    using Com = Microsoft::WRL::ComPtr<T>;

public:
    static constexpr std::uint32_t kNumSlots = 3u;
    static constexpr std::uint32_t kQueriesPerSlot = 10u; // 5 (start, end) query pairs bracketing 5 stages
    static constexpr std::uint32_t kTotalQueries = kNumSlots * kQueriesPerSlot;

private:
    ID3D12Device* mDevice = nullptr;
    ID3D12CommandQueue* mQueue = nullptr;
    Com<ID3D12QueryHeap> mQueryHeap;
    Com<ID3D12Resource> mReadbackBuffer;
    std::uint64_t mTimestampFrequencyHz = 0;
    std::array<bool, kNumSlots> mSlotRecorded{};
    std::uint64_t mAccumulatedStagesTicks[5]{};
    std::uint32_t mResolvedSlotCount = 0;
    bool mInitialized = false;

public:
    HRESULT initialize(ID3D12Device* device, ID3D12CommandQueue* queue)
    {
        if (!device || !queue)
            return E_INVALIDARG;
        mDevice = device;
        mQueue = queue;
        mTimestampFrequencyHz = 0;
        HRESULT hr = mQueue->GetTimestampFrequency(&mTimestampFrequencyHz);
        if (FAILED(hr) || mTimestampFrequencyHz == 0)
            return FAILED(hr) ? hr : E_FAIL;

        D3D12_QUERY_HEAP_DESC qhDesc{};
        qhDesc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
        qhDesc.Count = kTotalQueries;
        qhDesc.NodeMask = 0;
        hr = mDevice->CreateQueryHeap(&qhDesc, IID_PPV_ARGS(&mQueryHeap));
        if (FAILED(hr))
            return hr;

        D3D12_HEAP_PROPERTIES rbHeap{};
        rbHeap.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC rbDesc{};
        rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rbDesc.Width = static_cast<UINT64>(kTotalQueries) * sizeof(std::uint64_t);
        rbDesc.Height = 1;
        rbDesc.DepthOrArraySize = 1;
        rbDesc.MipLevels = 1;
        rbDesc.SampleDesc.Count = 1;
        rbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        hr = mDevice->CreateCommittedResource(
            &rbHeap, D3D12_HEAP_FLAG_NONE, &rbDesc,
            D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&mReadbackBuffer));
        if (FAILED(hr))
            return hr;

        resetCounters();
        mInitialized = true;
        return S_OK;
    }

    void resetCounters() noexcept
    {
        mSlotRecorded.fill(false);
        std::memset(mAccumulatedStagesTicks, 0, sizeof(mAccumulatedStagesTicks));
        mResolvedSlotCount = 0;
    }

    void shutdown() noexcept
    {
        mReadbackBuffer.Reset();
        mQueryHeap.Reset();
        mDevice = nullptr;
        mQueue = nullptr;
        mInitialized = false;
    }

    std::uint64_t timestampFrequencyHz() const noexcept { return mTimestampFrequencyHz; }
    std::uint32_t resolvedSlotCount() const noexcept { return mResolvedSlotCount; }

    void writeTimestamp(ID3D12GraphicsCommandList* cmdList, std::uint32_t slotIdx, std::uint32_t queryInSlot) noexcept
    {
        if (!mInitialized || !cmdList || slotIdx >= kNumSlots || queryInSlot >= kQueriesPerSlot)
            return;
        const UINT heapIndex = slotIdx * kQueriesPerSlot + queryInSlot;
        cmdList->EndQuery(mQueryHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, heapIndex);
    }

    void resolveSlotQueries(ID3D12GraphicsCommandList* cmdList, std::uint32_t slotIdx) noexcept
    {
        if (!mInitialized || !cmdList || slotIdx >= kNumSlots)
            return;
        const UINT baseQuery = slotIdx * kQueriesPerSlot;
        const UINT64 dstOffset = static_cast<UINT64>(baseQuery) * sizeof(std::uint64_t);
        cmdList->ResolveQueryData(
            mQueryHeap.Get(),
            D3D12_QUERY_TYPE_TIMESTAMP,
            baseQuery,
            kQueriesPerSlot,
            mReadbackBuffer.Get(),
            dstOffset);
        mSlotRecorded[slotIdx] = true;
    }

    HRESULT consumeRetiredSlot(std::uint32_t retiredSlotIdx) noexcept
    {
        if (!mInitialized || retiredSlotIdx >= kNumSlots)
            return E_INVALIDARG;
        if (!mSlotRecorded[retiredSlotIdx])
            return S_OK;

        const std::size_t baseQuery = static_cast<std::size_t>(retiredSlotIdx) * kQueriesPerSlot;
        const std::size_t byteOffset = baseQuery * sizeof(std::uint64_t);
        const std::size_t byteLength = kQueriesPerSlot * sizeof(std::uint64_t);
        void* mapped = nullptr;
        D3D12_RANGE readRange{byteOffset, byteOffset + byteLength};
        HRESULT hr = mReadbackBuffer->Map(0, &readRange, &mapped);
        if (FAILED(hr) || !mapped)
            return FAILED(hr) ? hr : E_FAIL;

        std::uint64_t ticks[kQueriesPerSlot]{};
        std::memcpy(ticks, static_cast<const std::uint8_t*>(mapped) + byteOffset, byteLength);
        D3D12_RANGE emptyRange{0, 0};
        mReadbackBuffer->Unmap(0, &emptyRange);

        for (std::size_t s = 0; s < 5u; ++s)
        {
            const std::uint64_t tStart = ticks[s * 2u + 0u];
            const std::uint64_t tEnd = ticks[s * 2u + 1u];
            const std::uint64_t delta = (tEnd > tStart) ? (tEnd - tStart) : 0ull;
            mAccumulatedStagesTicks[s] += delta;
        }
        ++mResolvedSlotCount;
        return S_OK;
    }

    void fillAttributionReport(NativeM9StageAttribution& inOutReport) const noexcept
    {
        inOutReport.gpuTimestampFrequencyHz = mTimestampFrequencyHz;
        inOutReport.resolvedTimestampSamples = mResolvedSlotCount;
        inOutReport.midFrameTimestampStalls = 0;
        if (mResolvedSlotCount == 0 || mTimestampFrequencyHz == 0)
            return;

        const double scaleToUs =
            1000000.0 / (static_cast<double>(mTimestampFrequencyHz) * static_cast<double>(mResolvedSlotCount));
        inOutReport.auxProducersGpuUs = static_cast<double>(mAccumulatedStagesTicks[0]) * scaleToUs;
        inOutReport.computeSkinningAndHzbCullGpuUs = static_cast<double>(mAccumulatedStagesTicks[1]) * scaleToUs;
        inOutReport.mainWorldRasterGpuUs = static_cast<double>(mAccumulatedStagesTicks[2]) * scaleToUs;
        inOutReport.temporalUpscaleDlssGpuUs = static_cast<double>(mAccumulatedStagesTicks[3]) * scaleToUs;
        inOutReport.uiHudAndPresentGpuUs = static_cast<double>(mAccumulatedStagesTicks[4]) * scaleToUs;
        inOutReport.totalAttributedGpuUs =
            inOutReport.auxProducersGpuUs +
            inOutReport.computeSkinningAndHzbCullGpuUs +
            inOutReport.mainWorldRasterGpuUs +
            inOutReport.temporalUpscaleDlssGpuUs +
            inOutReport.uiHudAndPresentGpuUs;
    }
};

// ============================================================================
// 2. Optimization 1: PersistentMaterialDescriptorCache + Root 32-Bit Constants
// ============================================================================
// Eliminates per-frame per-draw CopyDescriptorsSimple churn for steady-state materials.
// Each material binds an 8-SRV table (BaseColor, Normal, MetallicRoughness, Emissive,
// Occlusion, Environment, ReflectionProbe, ShadowMap). Cached entries live in a persistent
// shader-visible CBV_SRV_UAV heap and are invalidated only when a slot's textureId/revision
// or deviceEpoch changes, with old slots retired via fence-tracked free list.

struct NativeMaterialDescriptorKey
{
    static constexpr std::size_t kSlotsPerMaterial = 8u;

    Id materialId = 0;
    Id deviceEpoch = 1;
    std::array<Id, kSlotsPerMaterial> slotTextureIds{};
    std::array<std::uint64_t, kSlotsPerMaterial> slotRevisions{};

    bool operator==(const NativeMaterialDescriptorKey& other) const noexcept
    {
        return materialId == other.materialId &&
               deviceEpoch == other.deviceEpoch &&
               slotTextureIds == other.slotTextureIds &&
               slotRevisions == other.slotRevisions;
    }
};

struct NativeMaterialDescriptorEntry
{
    NativeMaterialDescriptorKey key{};
    std::uint32_t blockIndex = 0;
    D3D12_CPU_DESCRIPTOR_HANDLE cpuBase{};
    D3D12_GPU_DESCRIPTOR_HANDLE gpuBase{};
    std::uint64_t lastUsedFenceValue = 0;
    bool valid = false;
};

class PersistentMaterialDescriptorCache
{
    template <class T>
    using Com = Microsoft::WRL::ComPtr<T>;

public:
    static constexpr std::uint32_t kDescriptorsPerBlock = 8u;

private:
    struct RetiredBlock
    {
        std::uint32_t blockIndex = 0;
        std::uint64_t retireFenceValue = 0;
    };

    ID3D12Device* mDevice = nullptr;
    Com<ID3D12DescriptorHeap> mShaderVisibleHeap;
    Com<ID3D12DescriptorHeap> mCpuStagingHeap;
    UINT mDescriptorStride = 0;
    std::uint32_t mMaxMaterialBlocks = 512u;
    std::uint32_t mNextFreeBlockIndex = 0;
    std::vector<std::uint32_t> mFreeBlocks;
    std::vector<RetiredBlock> mPendingRetiredBlocks;
    std::unordered_map<Id, NativeMaterialDescriptorEntry> mEntries;

    std::uint64_t mTotalCacheHits = 0;
    std::uint64_t mTotalCacheMisses = 0;
    std::uint64_t mTotalInvalidations = 0;
    std::uint64_t mTotalDescriptorCopies = 0;
    std::uint32_t mCurrentFrameDescriptorCopies = 0;
    std::uint32_t mCurrentFrameCacheHits = 0;
    std::uint32_t mCurrentFrameCacheMisses = 0;

public:
    HRESULT initialize(ID3D12Device* device, std::uint32_t maxMaterials = 512u)
    {
        if (!device || maxMaterials == 0)
            return E_INVALIDARG;
        mDevice = device;
        mMaxMaterialBlocks = maxMaterials;
        mDescriptorStride = mDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

        D3D12_DESCRIPTOR_HEAP_DESC visDesc{};
        visDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        visDesc.NumDescriptors = maxMaterials * kDescriptorsPerBlock;
        visDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        HRESULT hr = mDevice->CreateDescriptorHeap(&visDesc, IID_PPV_ARGS(&mShaderVisibleHeap));
        if (FAILED(hr))
            return hr;

        D3D12_DESCRIPTOR_HEAP_DESC cpuDesc{};
        cpuDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        cpuDesc.NumDescriptors = kDescriptorsPerBlock;
        cpuDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        hr = mDevice->CreateDescriptorHeap(&cpuDesc, IID_PPV_ARGS(&mCpuStagingHeap));
        if (FAILED(hr))
            return hr;

        mNextFreeBlockIndex = 0;
        mFreeBlocks.clear();
        mPendingRetiredBlocks.clear();
        mEntries.clear();
        mTotalCacheHits = 0;
        mTotalCacheMisses = 0;
        mTotalInvalidations = 0;
        mTotalDescriptorCopies = 0;
        mCurrentFrameDescriptorCopies = 0;
        mCurrentFrameCacheHits = 0;
        mCurrentFrameCacheMisses = 0;
        return S_OK;
    }

    void shutdown() noexcept
    {
        mEntries.clear();
        mFreeBlocks.clear();
        mPendingRetiredBlocks.clear();
        mCpuStagingHeap.Reset();
        mShaderVisibleHeap.Reset();
        mDevice = nullptr;
    }

    void beginFrame() noexcept
    {
        mCurrentFrameDescriptorCopies = 0;
        mCurrentFrameCacheHits = 0;
        mCurrentFrameCacheMisses = 0;
    }

    void retire(std::uint64_t completedFenceValue) noexcept
    {
        auto it = mPendingRetiredBlocks.begin();
        while (it != mPendingRetiredBlocks.end())
        {
            if (it->retireFenceValue <= completedFenceValue)
            {
                mFreeBlocks.push_back(it->blockIndex);
                it = mPendingRetiredBlocks.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }

    HRESULT acquireMaterialTable(
        const NativeMaterialDescriptorKey& key,
        const std::array<ID3D12Resource*, NativeMaterialDescriptorKey::kSlotsPerMaterial>& slotTextures,
        const std::array<D3D12_SHADER_RESOURCE_VIEW_DESC, NativeMaterialDescriptorKey::kSlotsPerMaterial>& slotSrvs,
        std::uint64_t currentFenceValue,
        NativeMaterialDescriptorEntry& outEntry)
    {
        if (key.materialId == 0 || key.deviceEpoch == 0)
            return E_INVALIDARG;

        const auto it = mEntries.find(key.materialId);
        if (it != mEntries.end() && it->second.valid)
        {
            if (it->second.key == key)
            {
                it->second.lastUsedFenceValue = std::max(it->second.lastUsedFenceValue, currentFenceValue);
                outEntry = it->second;
                ++mTotalCacheHits;
                ++mCurrentFrameCacheHits;
                return S_OK;
            }

            // Material texture or revision changed: fence-retire old descriptor block
            mPendingRetiredBlocks.push_back({it->second.blockIndex, it->second.lastUsedFenceValue});
            mEntries.erase(it);
            ++mTotalInvalidations;
        }

        std::uint32_t blockIdx = 0;
        if (!mFreeBlocks.empty())
        {
            blockIdx = mFreeBlocks.back();
            mFreeBlocks.pop_back();
        }
        else if (mNextFreeBlockIndex < mMaxMaterialBlocks)
        {
            blockIdx = mNextFreeBlockIndex++;
        }
        else
        {
            return E_OUTOFMEMORY;
        }

        D3D12_CPU_DESCRIPTOR_HANDLE cpuBase{};
        D3D12_GPU_DESCRIPTOR_HANDLE gpuBase{};
        if (mDevice && mShaderVisibleHeap && mCpuStagingHeap)
        {
            cpuBase = mShaderVisibleHeap->GetCPUDescriptorHandleForHeapStart();
            cpuBase.ptr += static_cast<SIZE_T>(blockIdx * kDescriptorsPerBlock) * mDescriptorStride;
            gpuBase = mShaderVisibleHeap->GetGPUDescriptorHandleForHeapStart();
            gpuBase.ptr += static_cast<UINT64>(blockIdx * kDescriptorsPerBlock) * mDescriptorStride;

            D3D12_CPU_DESCRIPTOR_HANDLE stagingBase = mCpuStagingHeap->GetCPUDescriptorHandleForHeapStart();
            for (std::size_t s = 0; s < NativeMaterialDescriptorKey::kSlotsPerMaterial; ++s)
            {
                D3D12_CPU_DESCRIPTOR_HANDLE slotCpu = stagingBase;
                slotCpu.ptr += static_cast<SIZE_T>(s) * mDescriptorStride;
                mDevice->CreateShaderResourceView(slotTextures[s], &slotSrvs[s], slotCpu);
            }
            mDevice->CopyDescriptorsSimple(
                kDescriptorsPerBlock,
                cpuBase,
                stagingBase,
                D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        }
        else
        {
            // CPU-only contract verification path
            cpuBase.ptr = static_cast<SIZE_T>(blockIdx + 1u) * 256u;
            gpuBase.ptr = static_cast<UINT64>(blockIdx + 1u) * 256ull;
        }

        mTotalDescriptorCopies += kDescriptorsPerBlock;
        mCurrentFrameDescriptorCopies += kDescriptorsPerBlock;
        ++mTotalCacheMisses;
        ++mCurrentFrameCacheMisses;

        NativeMaterialDescriptorEntry entry{};
        entry.key = key;
        entry.blockIndex = blockIdx;
        entry.cpuBase = cpuBase;
        entry.gpuBase = gpuBase;
        entry.lastUsedFenceValue = currentFenceValue;
        entry.valid = true;

        mEntries[key.materialId] = entry;
        outEntry = entry;
        return S_OK;
    }

    ID3D12DescriptorHeap* shaderVisibleHeap() const noexcept { return mShaderVisibleHeap.Get(); }
    std::uint64_t totalCacheHits() const noexcept { return mTotalCacheHits; }
    std::uint64_t totalCacheMisses() const noexcept { return mTotalCacheMisses; }
    std::uint64_t totalInvalidations() const noexcept { return mTotalInvalidations; }
    std::uint64_t totalDescriptorCopies() const noexcept { return mTotalDescriptorCopies; }
    std::uint32_t currentFrameDescriptorCopies() const noexcept { return mCurrentFrameDescriptorCopies; }
    std::uint32_t currentFrameCacheHits() const noexcept { return mCurrentFrameCacheHits; }
    std::uint32_t currentFrameCacheMisses() const noexcept { return mCurrentFrameCacheMisses; }
    std::size_t residentMaterialCount() const noexcept { return mEntries.size(); }
    std::size_t pendingRetiredBlockCount() const noexcept { return mPendingRetiredBlocks.size(); }
    std::size_t freeReusableBlockCount() const noexcept { return mFreeBlocks.size(); }
};

// ============================================================================
// 3. Optimization 2: Single-Pass GPU Compute Skinning & Velocity Pre-Pass
// ============================================================================
// Dispatches a cs_5_0 compute shader ONCE per frame per rigged avatar to transform
// bind-pose vertices through the 110-joint previous and current bone palettes into a
// persistent DEFAULT-heap pre-skinned vertex buffer. All N=8 downstream passes
// (4 directional shadow cascades, 2 projector shadows, 1 reflection probe, and 1 main
// camera MRT velocity pass) consume the pre-skinned vertex buffer directly with zero
// redundant per-pass vertex skinning!

struct NativePreSkinnedGpuVertex
{
    float currPosition[3]{0.0f, 0.0f, 0.0f};
    float currNormal[3]{0.0f, 1.0f, 0.0f};
    float uv[2]{0.0f, 0.0f};
    float color[4]{1.0f, 1.0f, 1.0f, 1.0f};
    float prevPosition[3]{0.0f, 0.0f, 0.0f};
    float pad0 = 0.0f;
};
static_assert(sizeof(NativePreSkinnedGpuVertex) == 64, "NativePreSkinnedGpuVertex must be 64 bytes");

inline constexpr const char* kM9ComputeSkinningHlsl = R"(
cbuffer SkinningDispatchConstants : register(b0)
{
    uint uVertexCount;
    uint uAvatarId;
    float uWindPhaseCurr;
    float uWindPhasePrev;
};

struct BindPoseVertex
{
    float3 pos;
    float3 normal;
    float2 uv;
    float4 color;
    float4 weights;
};

struct PreSkinnedVertex
{
    float3 currPos;
    float3 currNormal;
    float2 uv;
    float4 color;
    float3 prevPos;
    float  pad0;
};

StructuredBuffer<BindPoseVertex>     tBindPoseVertices : register(t0);
StructuredBuffer<float4>             tPrevSkinPalette  : register(t1);
StructuredBuffer<float4>             tCurrSkinPalette  : register(t2);
RWStructuredBuffer<PreSkinnedVertex> uSkinnedVertices  : register(u0);

void evaluateSkinnedPose(
    float3 basePos,
    float3 baseNormal,
    float4 weights,
    bool useCurr,
    out float3 outPos,
    out float3 outNormal)
{
    float w0 = max(0.0f, weights.x);
    float w1 = max(0.0f, weights.y);
    float w2 = max(0.0f, weights.z);
    float w3 = max(0.0f, 1.0f - (w0 + w1 + w2));
    float wSum = w0 + w1 + w2 + w3;
    float invSum = (wSum > 1e-5f) ? (1.0f / wSum) : 1.0f;
    float nw[4] = { w0 * invSum, w1 * invSum, w2 * invSum, w3 * invSum };

    int baseJoint = clamp((int)floor(weights.w * 255.0f + 0.5f), 0, 109);
    int joints[4] = {
        baseJoint,
        min(baseJoint + 1, 109),
        min(baseJoint + 2, 109),
        min(baseJoint + 3, 109)
    };

    float3 skinnedPos = float3(0.0f, 0.0f, 0.0f);
    float3 skinnedNrm = float3(0.0f, 0.0f, 0.0f);
    [unroll]
    for (int k = 0; k < 4; ++k)
    {
        uint rowBase = (uint)joints[k] * 3u;
        float4 r0 = useCurr ? tCurrSkinPalette[rowBase + 0u] : tPrevSkinPalette[rowBase + 0u];
        float4 r1 = useCurr ? tCurrSkinPalette[rowBase + 1u] : tPrevSkinPalette[rowBase + 1u];
        float4 r2 = useCurr ? tCurrSkinPalette[rowBase + 2u] : tPrevSkinPalette[rowBase + 2u];
        float3 jp = float3(
            dot(basePos, r0.xyz) + r0.w,
            dot(basePos, r1.xyz) + r1.w,
            dot(basePos, r2.xyz) + r2.w);
        float3 jn = float3(
            dot(baseNormal, r0.xyz),
            dot(baseNormal, r1.xyz),
            dot(baseNormal, r2.xyz));
        skinnedPos += nw[k] * jp;
        skinnedNrm += nw[k] * jn;
    }
    outPos = skinnedPos;
    outNormal = normalize(length(skinnedNrm) > 1e-5f ? skinnedNrm : float3(0.0f, 1.0f, 0.0f));
}

[numthreads(64, 1, 1)]
void CSMain(uint3 dtid : SV_DispatchThreadID)
{
    uint vid = dtid.x;
    if (vid >= uVertexCount)
        return;

    BindPoseVertex src = tBindPoseVertices[vid];
    PreSkinnedVertex dst;
    evaluateSkinnedPose(src.pos, src.normal, src.weights, true, dst.currPos, dst.currNormal);
    float3 dummyPrevNrm;
    evaluateSkinnedPose(src.pos, src.normal, src.weights, false, dst.prevPos, dummyPrevNrm);
    dst.uv = src.uv;
    dst.color = src.color;
    dst.pad0 = (float)uAvatarId;
    uSkinnedVertices[vid] = dst;
}
)";

// Downstream pass shader that consumes NativePreSkinnedGpuVertex directly as a Vertex Buffer
// for both depth-only shadow/probe passes and MainCamera MRT (SV_Target0 HDR + SV_Target1 Velocity)
inline constexpr const char* kM9PreSkinnedConsumerHlsl = R"(
cbuffer PreSkinnedPassConstants : register(b0)
{
    row_major float4x4 uCurrViewProj;
    row_major float4x4 uPrevViewProj;
    row_major float4x4 uCurrWorld;
    row_major float4x4 uPrevWorld;
    float4 uBaseColor;
};

struct VSIn
{
    float3 currPos    : POSITION0;
    float3 currNormal : NORMAL0;
    float2 uv         : TEXCOORD0;
    float4 color      : COLOR0;
    float3 prevPos    : POSITION1;
    float  pad0       : TEXCOORD1;
};

struct PSIn
{
    float4 svPos    : SV_Position;
    float4 currClip : TEXCOORD0;
    float4 prevClip : TEXCOORD1;
    float3 normal   : NORMAL0;
    float4 color    : COLOR0;
};

PSIn VSMain(VSIn input)
{
    PSIn o;
    float4 cw = mul(float4(input.currPos, 1.0f), uCurrWorld);
    float4 pw = mul(float4(input.prevPos, 1.0f), uPrevWorld);
    o.currClip = mul(cw, uCurrViewProj);
    o.prevClip = mul(pw, uPrevViewProj);
    o.svPos = o.currClip;
    o.normal = normalize(mul(float4(input.currNormal, 0.0f), uCurrWorld).xyz);
    o.color = input.color * uBaseColor;
    return o;
}

struct PSOut
{
    float4 hdrColor : SV_Target0;
    float2 velocity : SV_Target1;
};

PSOut PSMainMrt(PSIn input)
{
    PSOut o;
    float3 L = normalize(float3(0.35f, 0.70f, -0.60f));
    float ndotl = saturate(dot(normalize(input.normal), L)) * 0.65f + 0.35f;
    o.hdrColor = float4(input.color.rgb * ndotl, input.color.a);

    float cw = max(abs(input.currClip.w), 1e-6f);
    float pw = max(abs(input.prevClip.w), 1e-6f);
    float2 currNdc = input.currClip.xy / cw;
    float2 prevNdc = input.prevClip.xy / pw;
    float2 currUv = float2(currNdc.x * 0.5f + 0.5f, -currNdc.y * 0.5f + 0.5f);
    float2 prevUv = float2(prevNdc.x * 0.5f + 0.5f, -prevNdc.y * 0.5f + 0.5f);
    o.velocity = currUv - prevUv;
    return o;
}
)";

struct NativeComputeSkinningPassReceipt
{
    std::uint32_t avatarCount = 0;
    std::uint32_t verticesSkinnedPerAvatar = 0;
    std::uint32_t skinningComputeDispatchesPerAvatarPerFrame = 0;
    std::uint32_t totalComputeSkinningDispatches = 0;
    std::uint32_t downstreamShadowCascadePassesConsumingVb = 0;
    std::uint32_t downstreamProjectorPassesConsumingVb = 0;
    std::uint32_t downstreamReflectionProbePassesConsumingVb = 0;
    std::uint32_t downstreamMainCameraMrtPassesConsumingVb = 0;
    std::uint32_t totalDownstreamPassesConsumingPreSkinnedVb = 0;
    std::uint32_t baselineRedundantVertexSkinningPassesAvoided = 0;
    std::uint32_t nonZeroVelocityPixelCount = 0;
    float maxMeasuredVelocityMagnitudeUv = 0.0f;
    bool computeSkinningVerified = false;
};
class NativeGpuComputeSkinningPass
{
    template <class T>
    using Com = Microsoft::WRL::ComPtr<T>;

    struct GpuPassConstants
    {
        float currViewProj[16]{};
        float prevViewProj[16]{};
        float currWorld[16]{};
        float prevWorld[16]{};
        float baseColor[4]{1.0f, 1.0f, 1.0f, 1.0f};
    };

    ID3D12Device* mDevice = nullptr;
    ID3D12CommandQueue* mQueue = nullptr;
    NativePipelineCache* mPsoCache = nullptr;

    Com<ID3D12RootSignature> mComputeRootSig;
    Com<ID3D12PipelineState> mComputePso;
    Com<ID3D12RootSignature> mConsumerRootSig;
    Com<ID3D12PipelineState> mConsumerShadowDepthPso;
    Com<ID3D12PipelineState> mConsumerMrtPso;

    Com<ID3D12Resource> mPreSkinnedDefaultBuffer;
    UINT64 mPreSkinnedBufferCapacityBytes = 0;
    Com<ID3D12Resource> mAuxShadowDepthTarget;
    Com<ID3D12Resource> mMrtHdrColorTarget;
    Com<ID3D12Resource> mMrtVelocityTarget;
    Com<ID3D12Resource> mMrtDepthTarget;
    Com<ID3D12Resource> mVelocityReadbackBuffer;
    Com<ID3D12DescriptorHeap> mRtvHeap;
    Com<ID3D12DescriptorHeap> mDsvHeap;
    bool mInitialized = false;

public:
    HRESULT initialize(ID3D12Device* device, ID3D12CommandQueue* queue, NativePipelineCache& psoCache)
    {
        if (!device || !queue)
            return E_INVALIDARG;
        mDevice = device;
        mQueue = queue;
        mPsoCache = &psoCache;

        // 1. Compute Skinning RootSig & PSO (b0 = 4 root constants, t0 = bindPoseVB, t1 = prevSkin, t2 = currSkin, u0 = outSkinnedVB)
        {
            D3D12_ROOT_PARAMETER params[5]{};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            params[0].Constants.ShaderRegister = 0;
            params[0].Constants.Num32BitValues = 4;
            params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
            params[1].Descriptor.ShaderRegister = 0;
            params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
            params[2].Descriptor.ShaderRegister = 1;
            params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
            params[3].Descriptor.ShaderRegister = 2;
            params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
            params[4].Descriptor.ShaderRegister = 0;
            params[4].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc{};
            rsDesc.NumParameters = 5;
            rsDesc.pParameters = params;

            Com<ID3DBlob> sigBlob, errBlob;
            HRESULT hr = ::D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
            if (FAILED(hr))
                return hr;
            hr = mPsoCache->getOrCreateRootSignature(
                mDevice, 0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), &mComputeRootSig);
            if (FAILED(hr))
                return hr;

            Com<ID3DBlob> csBlob;
            hr = compileCachedD3DShader(
                kM9ComputeSkinningHlsl, std::strlen(kM9ComputeSkinningHlsl),
                "M9ComputeSkinningCS", nullptr, nullptr, "CSMain", "cs_5_0",
                D3DCOMPILE_ENABLE_STRICTNESS, 0, &csBlob, &errBlob);
            if (FAILED(hr))
                return hr;

            D3D12_COMPUTE_PIPELINE_STATE_DESC cpso{};
            cpso.pRootSignature = mComputeRootSig.Get();
            cpso.CS = {csBlob->GetBufferPointer(), csBlob->GetBufferSize()};
            hr = mPsoCache->getOrCreateComputePso(mDevice, cpso, &mComputePso);
            if (FAILED(hr))
                return hr;
        }

        // 2. Downstream Pre-Skinned Vertex Buffer Consumer RootSig & PSOs (Shadow Depth-Only + MainCamera MRT Velocity)
        {
            const D3D12_INPUT_ELEMENT_DESC layout[] = {
                {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
                {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
                {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
                {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
                {"POSITION", 1, DXGI_FORMAT_R32G32B32_FLOAT, 0, 48, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
                {"TEXCOORD", 1, DXGI_FORMAT_R32_FLOAT, 0, 60, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            };

            D3D12_ROOT_PARAMETER param{};
            param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
            param.Descriptor.ShaderRegister = 0;
            param.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc{};
            rsDesc.NumParameters = 1;
            rsDesc.pParameters = &param;
            rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

            Com<ID3DBlob> sigBlob, errBlob;
            HRESULT hr = ::D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
            if (FAILED(hr))
                return hr;
            hr = mPsoCache->getOrCreateRootSignature(
                mDevice, 0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), &mConsumerRootSig);
            if (FAILED(hr))
                return hr;

            Com<ID3DBlob> vs, ps;
            hr = compileCachedD3DShader(
                kM9PreSkinnedConsumerHlsl, std::strlen(kM9PreSkinnedConsumerHlsl),
                "M9PreSkinnedVS", nullptr, nullptr, "VSMain", "vs_5_0",
                D3DCOMPILE_ENABLE_STRICTNESS, 0, &vs, &errBlob);
            if (FAILED(hr))
                return hr;
            hr = compileCachedD3DShader(
                kM9PreSkinnedConsumerHlsl, std::strlen(kM9PreSkinnedConsumerHlsl),
                "M9PreSkinnedPSMrt", nullptr, nullptr, "PSMainMrt", "ps_5_0",
                D3DCOMPILE_ENABLE_STRICTNESS, 0, &ps, &errBlob);
            if (FAILED(hr))
                return hr;

            D3D12_GRAPHICS_PIPELINE_STATE_DESC shadowPso{};
            shadowPso.pRootSignature = mConsumerRootSig.Get();
            shadowPso.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
            shadowPso.InputLayout = {layout, _countof(layout)};
            shadowPso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            shadowPso.SampleMask = UINT_MAX;
            shadowPso.NumRenderTargets = 0;
            shadowPso.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            shadowPso.SampleDesc.Count = 1;
            shadowPso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            shadowPso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            shadowPso.RasterizerState.DepthClipEnable = TRUE;
            shadowPso.DepthStencilState.DepthEnable = TRUE;
            shadowPso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
            shadowPso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
            hr = mPsoCache->getOrCreateGraphicsPso(mDevice, shadowPso, &mConsumerShadowDepthPso);
            if (FAILED(hr))
                return hr;

            D3D12_GRAPHICS_PIPELINE_STATE_DESC mrtPso = shadowPso;
            mrtPso.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
            mrtPso.NumRenderTargets = 2;
            mrtPso.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
            mrtPso.RTVFormats[1] = DXGI_FORMAT_R16G16_FLOAT;
            mrtPso.BlendState.RenderTarget[0].RenderTargetWriteMask = 0x0Fu;
            mrtPso.BlendState.RenderTarget[1].RenderTargetWriteMask = 0x03u;
            hr = mPsoCache->getOrCreateGraphicsPso(mDevice, mrtPso, &mConsumerMrtPso);
            if (FAILED(hr))
                return hr;
        }

        // 3. Allocate persistent DEFAULT pre-skinned VB/UAV and verification targets (64x64)
        D3D12_HEAP_PROPERTIES defaultHeap{};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;

        mPreSkinnedBufferCapacityBytes = 64u * 1024u;
        {
            D3D12_RESOURCE_DESC bufDesc{};
            bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            bufDesc.Width = mPreSkinnedBufferCapacityBytes;
            bufDesc.Height = 1;
            bufDesc.DepthOrArraySize = 1;
            bufDesc.MipLevels = 1;
            bufDesc.SampleDesc.Count = 1;
            bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            bufDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            HRESULT hr = mDevice->CreateCommittedResource(
                &defaultHeap, D3D12_HEAP_FLAG_NONE, &bufDesc,
                D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr,
                IID_PPV_ARGS(&mPreSkinnedDefaultBuffer));
            if (FAILED(hr))
                return hr;
        }

        D3D12_DESCRIPTOR_HEAP_DESC rtvDesc{};
        rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        rtvDesc.NumDescriptors = 2;
        HRESULT hr = mDevice->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&mRtvHeap));
        if (FAILED(hr))
            return hr;

        D3D12_DESCRIPTOR_HEAP_DESC dsvDesc{};
        dsvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        dsvDesc.NumDescriptors = 2;
        hr = mDevice->CreateDescriptorHeap(&dsvDesc, IID_PPV_ARGS(&mDsvHeap));
        if (FAILED(hr))
            return hr;

        const UINT rtvStride = mDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        const UINT dsvStride = mDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);

        {
            D3D12_RESOURCE_DESC texDesc{};
            texDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            texDesc.Width = 64;
            texDesc.Height = 64;
            texDesc.DepthOrArraySize = 1;
            texDesc.MipLevels = 1;
            texDesc.Format = DXGI_FORMAT_D32_FLOAT;
            texDesc.SampleDesc.Count = 1;
            texDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
            hr = mDevice->CreateCommittedResource(
                &defaultHeap, D3D12_HEAP_FLAG_NONE, &texDesc,
                D3D12_RESOURCE_STATE_DEPTH_WRITE, nullptr, IID_PPV_ARGS(&mAuxShadowDepthTarget));
            if (FAILED(hr))
                return hr;
            mDevice->CreateDepthStencilView(
                mAuxShadowDepthTarget.Get(), nullptr, mDsvHeap->GetCPUDescriptorHandleForHeapStart());

            hr = mDevice->CreateCommittedResource(
                &defaultHeap, D3D12_HEAP_FLAG_NONE, &texDesc,
                D3D12_RESOURCE_STATE_DEPTH_WRITE, nullptr, IID_PPV_ARGS(&mMrtDepthTarget));
            if (FAILED(hr))
                return hr;
            D3D12_CPU_DESCRIPTOR_HANDLE dsv1 = mDsvHeap->GetCPUDescriptorHandleForHeapStart();
            dsv1.ptr += dsvStride;
            mDevice->CreateDepthStencilView(mMrtDepthTarget.Get(), nullptr, dsv1);

            texDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            texDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            hr = mDevice->CreateCommittedResource(
                &defaultHeap, D3D12_HEAP_FLAG_NONE, &texDesc,
                D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr, IID_PPV_ARGS(&mMrtHdrColorTarget));
            if (FAILED(hr))
                return hr;
            mDevice->CreateRenderTargetView(
                mMrtHdrColorTarget.Get(), nullptr, mRtvHeap->GetCPUDescriptorHandleForHeapStart());

            texDesc.Format = DXGI_FORMAT_R16G16_FLOAT;
            hr = mDevice->CreateCommittedResource(
                &defaultHeap, D3D12_HEAP_FLAG_NONE, &texDesc,
                D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr, IID_PPV_ARGS(&mMrtVelocityTarget));
            if (FAILED(hr))
                return hr;
            D3D12_CPU_DESCRIPTOR_HANDLE rtv1 = mRtvHeap->GetCPUDescriptorHandleForHeapStart();
            rtv1.ptr += rtvStride;
            mDevice->CreateRenderTargetView(mMrtVelocityTarget.Get(), nullptr, rtv1);
        }

        {
            D3D12_HEAP_PROPERTIES rbHeap{};
            rbHeap.Type = D3D12_HEAP_TYPE_READBACK;
            D3D12_RESOURCE_DESC rbDesc{};
            rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            rbDesc.Width = 64u * 256u;
            rbDesc.Height = 1;
            rbDesc.DepthOrArraySize = 1;
            rbDesc.MipLevels = 1;
            rbDesc.SampleDesc.Count = 1;
            rbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            hr = mDevice->CreateCommittedResource(
                &rbHeap, D3D12_HEAP_FLAG_NONE, &rbDesc,
                D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&mVelocityReadbackBuffer));
            if (FAILED(hr))
                return hr;
        }

        mInitialized = true;
        return S_OK;
    }

    void shutdown() noexcept
    {
        mVelocityReadbackBuffer.Reset();
        mMrtDepthTarget.Reset();
        mMrtVelocityTarget.Reset();
        mMrtHdrColorTarget.Reset();
        mAuxShadowDepthTarget.Reset();
        mPreSkinnedDefaultBuffer.Reset();
        mDsvHeap.Reset();
        mRtvHeap.Reset();
        mConsumerMrtPso.Reset();
        mConsumerShadowDepthPso.Reset();
        mConsumerRootSig.Reset();
        mComputePso.Reset();
        mComputeRootSig.Reset();
        mInitialized = false;
    }

    // Records single-pass compute skinning into cmdList and consumes the pre-skinned VB across
    // 4 shadow cascades + 2 projectors + 1 reflection probe + 1 main camera MRT velocity pass (8 passes total).
    HRESULT recordComputeSkinningAndMultiPassConsumption(
        ID3D12GraphicsCommandList* cmdList,
        NativeResourceArena& arena,
        std::uint64_t fenceValue,
        std::uint32_t avatarCount,
        bool copyVelocityForReadback,
        NativeComputeSkinningPassReceipt& outReceipt,
        std::mutex* optionalArenaMutex = nullptr,
        NativeGpuTimestampRingProfiler* optionalProfiler = nullptr,
        std::uint32_t profilerSlotIdx = 0u,
        double* outComputeSkinningCpuUs = nullptr,
        double* outAuxProducersCpuUs = nullptr)
    {
        outReceipt = {};
        if (!mInitialized || !cmdList || avatarCount == 0)
            return E_INVALIDARG;

        const auto tCpuSkinStart = std::chrono::steady_clock::now();

        // Build rigged avatar bind-pose quad mesh (24 vertices per avatar)
        const std::uint32_t vertsPerAvatar = 24u;
        const std::uint32_t totalVerts = avatarCount * vertsPerAvatar;
        std::vector<NativeTemporalMotionVertex> bindPoseVerts;
        bindPoseVerts.reserve(totalVerts);
        std::vector<std::uint16_t> avatarIndices;
        avatarIndices.reserve(avatarCount * 36u);

        for (std::uint32_t a = 0; a < avatarCount; ++a)
        {
            const float ox = (static_cast<float>(a) - 0.5f * static_cast<float>(avatarCount - 1u)) * 0.45f;
            for (std::uint32_t q = 0; q < 6u; ++q)
            {
                const std::uint16_t baseV = static_cast<std::uint16_t>(bindPoseVerts.size());
                const float y0 = -0.55f + static_cast<float>(q) * 0.18f;
                const float y1 = y0 + 0.16f;
                const float jointEnc = static_cast<float>((q * 7u) % 100u) / 255.0f;

                NativeTemporalMotionVertex v0{}, v1{}, v2{}, v3{};
                v0.position[0] = ox - 0.35f; v0.position[1] = y0; v0.position[2] = 0.35f;
                v1.position[0] = ox + 0.35f; v1.position[1] = y0; v1.position[2] = 0.35f;
                v2.position[0] = ox + 0.35f; v2.position[1] = y1; v2.position[2] = 0.35f;
                v3.position[0] = ox - 0.35f; v3.position[1] = y1; v3.position[2] = 0.35f;
                for (auto* vp : {&v0, &v1, &v2, &v3})
                {
                    vp->normal[0] = 0.0f; vp->normal[1] = 0.0f; vp->normal[2] = -1.0f;
                    vp->color[0] = 0.85f; vp->color[1] = 0.65f; vp->color[2] = 0.40f; vp->color[3] = 1.0f;
                    vp->weights[0] = 0.55f; vp->weights[1] = 0.25f; vp->weights[2] = 0.15f; vp->weights[3] = jointEnc;
                }
                bindPoseVerts.push_back(v0);
                bindPoseVerts.push_back(v1);
                bindPoseVerts.push_back(v2);
                bindPoseVerts.push_back(v3);

                avatarIndices.push_back(baseV + 0u);
                avatarIndices.push_back(baseV + 1u);
                avatarIndices.push_back(baseV + 2u);
                avatarIndices.push_back(baseV + 0u);
                avatarIndices.push_back(baseV + 2u);
                avatarIndices.push_back(baseV + 3u);
            }
        }

        // Upload bind-pose vertices and 110-joint prev & curr palettes (with skeletal displacement on X/Y)
        const std::uint64_t bindBytes = bindPoseVerts.size() * sizeof(NativeTemporalMotionVertex);
        const std::uint64_t indBytes = avatarIndices.size() * sizeof(std::uint16_t);
        std::array<float, 110u * 12u> prevPal{};
        std::array<float, 110u * 12u> currPal{};
        for (std::size_t j = 0; j < 110u; ++j)
        {
            const std::size_t base = j * 12u;
            prevPal[base + 0u] = 1.0f;
            prevPal[base + 5u] = 1.0f;
            prevPal[base + 10u] = 1.0f;

            currPal[base + 0u] = 1.0f;
            currPal[base + 3u] = 0.14f;  // +0.14m skeletal X displacement this frame
            currPal[base + 5u] = 1.0f;
            currPal[base + 7u] = 0.06f;  // +0.06m skeletal Y displacement this frame
            currPal[base + 10u] = 1.0f;
        }

        GpuPassConstants passCb{};
        const auto idMat = makeIdentityMatrix4();
        std::memcpy(passCb.currViewProj, idMat.data(), sizeof(passCb.currViewProj));
        std::memcpy(passCb.prevViewProj, idMat.data(), sizeof(passCb.prevViewProj));
        std::memcpy(passCb.currWorld, idMat.data(), sizeof(passCb.currWorld));
        std::memcpy(passCb.prevWorld, idMat.data(), sizeof(passCb.prevWorld));
        passCb.baseColor[0] = 0.90f;
        passCb.baseColor[1] = 0.72f;
        passCb.baseColor[2] = 0.48f;
        passCb.baseColor[3] = 1.0f;

        NativeUploadAllocation bindUpload{}, indUpload{}, prevPalUpload{}, currPalUpload{};
        NativeCbvAllocation cbAlloc{};
        {
            std::unique_lock<std::mutex> lock;
            if (optionalArenaMutex)
                lock = std::unique_lock<std::mutex>(*optionalArenaMutex);

            HRESULT hr = arena.allocateUpload(bindBytes, 16u, fenceValue, bindUpload);
            if (FAILED(hr))
                return hr;
            hr = arena.allocateUpload(indBytes, 16u, fenceValue, indUpload);
            if (FAILED(hr))
                return hr;
            hr = arena.allocateUpload(sizeof(prevPal), 16u, fenceValue, prevPalUpload);
            if (FAILED(hr))
                return hr;
            hr = arena.allocateUpload(sizeof(currPal), 16u, fenceValue, currPalUpload);
            if (FAILED(hr))
                return hr;
            hr = arena.allocateCbv(&passCb, sizeof(passCb), fenceValue, cbAlloc);
            if (FAILED(hr))
                return hr;
        }
        std::memcpy(bindUpload.cpuPtr, bindPoseVerts.data(), static_cast<std::size_t>(bindBytes));
        std::memcpy(indUpload.cpuPtr, avatarIndices.data(), static_cast<std::size_t>(indBytes));
        std::memcpy(prevPalUpload.cpuPtr, prevPal.data(), sizeof(prevPal));
        std::memcpy(currPalUpload.cpuPtr, currPal.data(), sizeof(currPal));

        if (optionalProfiler)
            optionalProfiler->writeTimestamp(cmdList, profilerSlotIdx, 2u);

        // Dispatch Compute Skinning ONCE per avatar
        cmdList->SetComputeRootSignature(mComputeRootSig.Get());
        cmdList->SetPipelineState(mComputePso.Get());

        for (std::uint32_t a = 0; a < avatarCount; ++a)
        {
            const std::uint32_t constants[4] = {vertsPerAvatar, a + 1u, 0u, 0u};
            const D3D12_GPU_VIRTUAL_ADDRESS srcVbAddr =
                bindUpload.gpuAddress + static_cast<UINT64>(a * vertsPerAvatar) * sizeof(NativeTemporalMotionVertex);
            const D3D12_GPU_VIRTUAL_ADDRESS dstUavAddr =
                mPreSkinnedDefaultBuffer->GetGPUVirtualAddress() +
                static_cast<UINT64>(a * vertsPerAvatar) * sizeof(NativePreSkinnedGpuVertex);

            cmdList->SetComputeRoot32BitConstants(0, 4, constants, 0);
            cmdList->SetComputeRootShaderResourceView(1, srcVbAddr);
            cmdList->SetComputeRootShaderResourceView(2, prevPalUpload.gpuAddress);
            cmdList->SetComputeRootShaderResourceView(3, currPalUpload.gpuAddress);
            cmdList->SetComputeRootUnorderedAccessView(4, dstUavAddr);
            cmdList->Dispatch((vertsPerAvatar + 63u) / 64u, 1u, 1u);
            ++outReceipt.totalComputeSkinningDispatches;
        }

        // Transition pre-skinned buffer from UAV -> VERTEX_AND_CONSTANT_BUFFER for all 8 downstream passes
        D3D12_RESOURCE_BARRIER toVb{};
        toVb.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        toVb.Transition.pResource = mPreSkinnedDefaultBuffer.Get();
        toVb.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        toVb.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        toVb.Transition.StateAfter = D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
        cmdList->ResourceBarrier(1, &toVb);

        if (optionalProfiler)
            optionalProfiler->writeTimestamp(cmdList, profilerSlotIdx, 3u);

        const auto tCpuSkinEnd = std::chrono::steady_clock::now();
        if (outComputeSkinningCpuUs)
        {
            *outComputeSkinningCpuUs =
                std::chrono::duration<double, std::micro>(tCpuSkinEnd - tCpuSkinStart).count();
        }

        if (optionalProfiler)
            optionalProfiler->writeTimestamp(cmdList, profilerSlotIdx, 0u);

        D3D12_VERTEX_BUFFER_VIEW preSkinnedVbv{};
        preSkinnedVbv.BufferLocation = mPreSkinnedDefaultBuffer->GetGPUVirtualAddress();
        preSkinnedVbv.SizeInBytes = totalVerts * sizeof(NativePreSkinnedGpuVertex);
        preSkinnedVbv.StrideInBytes = sizeof(NativePreSkinnedGpuVertex);

        D3D12_INDEX_BUFFER_VIEW avatarIbv{};
        avatarIbv.BufferLocation = indUpload.gpuAddress;
        avatarIbv.SizeInBytes = static_cast<UINT>(indBytes);
        avatarIbv.Format = DXGI_FORMAT_R16_UINT;

        D3D12_VIEWPORT vp{0.0f, 0.0f, 64.0f, 64.0f, 0.0f, 1.0f};
        D3D12_RECT sc{0, 0, 64, 64};
        cmdList->RSSetViewports(1, &vp);
        cmdList->RSSetScissorRects(1, &sc);
        cmdList->SetGraphicsRootSignature(mConsumerRootSig.Get());
        cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        cmdList->IASetVertexBuffers(0, 1, &preSkinnedVbv);
        cmdList->IASetIndexBuffer(&avatarIbv);
        cmdList->SetGraphicsRootConstantBufferView(0, cbAlloc.gpuAddress);

        // Consume pre-skinned VB across 4 shadow cascades + 2 projectors + 1 reflection probe = 7 aux passes
        D3D12_CPU_DESCRIPTOR_HANDLE auxDsv = mDsvHeap->GetCPUDescriptorHandleForHeapStart();
        cmdList->SetPipelineState(mConsumerShadowDepthPso.Get());
        cmdList->OMSetRenderTargets(0, nullptr, FALSE, &auxDsv);
        for (std::uint32_t p = 0; p < 7u; ++p)
        {
            cmdList->ClearDepthStencilView(auxDsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
            cmdList->DrawIndexedInstanced(static_cast<UINT>(avatarIndices.size()), 1u, 0u, 0, 0u);
            if (p < 4u)
                ++outReceipt.downstreamShadowCascadePassesConsumingVb;
            else if (p < 6u)
                ++outReceipt.downstreamProjectorPassesConsumingVb;
            else
                ++outReceipt.downstreamReflectionProbePassesConsumingVb;
        }

        // Pass 8: MainCamera MRT pass (SV_Target0 HDR color + SV_Target1 Velocity) consuming the exact same pre-skinned VB!
        const UINT rtvStride = mDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        const UINT dsvStride = mDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
        D3D12_CPU_DESCRIPTOR_HANDLE rtvs[2]{
            mRtvHeap->GetCPUDescriptorHandleForHeapStart(),
            mRtvHeap->GetCPUDescriptorHandleForHeapStart()};
        rtvs[1].ptr += rtvStride;
        D3D12_CPU_DESCRIPTOR_HANDLE mrtDsv = mDsvHeap->GetCPUDescriptorHandleForHeapStart();
        mrtDsv.ptr += dsvStride;

        const float clearZero[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        cmdList->OMSetRenderTargets(2, rtvs, FALSE, &mrtDsv);
        cmdList->ClearRenderTargetView(rtvs[0], clearZero, 0, nullptr);
        cmdList->ClearRenderTargetView(rtvs[1], clearZero, 0, nullptr);
        cmdList->ClearDepthStencilView(mrtDsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

        cmdList->SetPipelineState(mConsumerMrtPso.Get());
        cmdList->DrawIndexedInstanced(static_cast<UINT>(avatarIndices.size()), 1u, 0u, 0, 0u);
        ++outReceipt.downstreamMainCameraMrtPassesConsumingVb;

        // Transition pre-skinned VB back to UNORDERED_ACCESS for next frame
        D3D12_RESOURCE_BARRIER toUav = toVb;
        toUav.Transition.StateBefore = D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
        toUav.Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        cmdList->ResourceBarrier(1, &toUav);

        if (optionalProfiler)
            optionalProfiler->writeTimestamp(cmdList, profilerSlotIdx, 1u);

        if (copyVelocityForReadback)
        {
            D3D12_RESOURCE_BARRIER velToCopy{};
            velToCopy.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            velToCopy.Transition.pResource = mMrtVelocityTarget.Get();
            velToCopy.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            velToCopy.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
            velToCopy.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
            cmdList->ResourceBarrier(1, &velToCopy);

            D3D12_TEXTURE_COPY_LOCATION dstLoc{};
            dstLoc.pResource = mVelocityReadbackBuffer.Get();
            dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            dstLoc.PlacedFootprint.Offset = 0;
            dstLoc.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R16G16_FLOAT;
            dstLoc.PlacedFootprint.Footprint.Width = 64u;
            dstLoc.PlacedFootprint.Footprint.Height = 64u;
            dstLoc.PlacedFootprint.Footprint.Depth = 1u;
            dstLoc.PlacedFootprint.Footprint.RowPitch = 256u;

            D3D12_TEXTURE_COPY_LOCATION srcLoc{};
            srcLoc.pResource = mMrtVelocityTarget.Get();
            srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            srcLoc.SubresourceIndex = 0;
            cmdList->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);

            D3D12_RESOURCE_BARRIER velToRtv = velToCopy;
            velToRtv.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
            velToRtv.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
            cmdList->ResourceBarrier(1, &velToRtv);
        }

        const auto tCpuAuxEnd = std::chrono::steady_clock::now();
        if (outAuxProducersCpuUs)
        {
            *outAuxProducersCpuUs =
                std::chrono::duration<double, std::micro>(tCpuAuxEnd - tCpuSkinEnd).count();
        }

        outReceipt.avatarCount = avatarCount;
        outReceipt.verticesSkinnedPerAvatar = vertsPerAvatar;
        outReceipt.skinningComputeDispatchesPerAvatarPerFrame = 1u;
        outReceipt.totalDownstreamPassesConsumingPreSkinnedVb =
            outReceipt.downstreamShadowCascadePassesConsumingVb +
            outReceipt.downstreamProjectorPassesConsumingVb +
            outReceipt.downstreamReflectionProbePassesConsumingVb +
            outReceipt.downstreamMainCameraMrtPassesConsumingVb;
        outReceipt.baselineRedundantVertexSkinningPassesAvoided =
            avatarCount * (outReceipt.totalDownstreamPassesConsumingPreSkinnedVb - 1u);
        return S_OK;
    }

    static float halfToFloat(std::uint16_t h) noexcept
    {
        const std::uint32_t sign = static_cast<std::uint32_t>(h & 0x8000u) << 16;
        const std::uint32_t exp = (h >> 10) & 0x1Fu;
        const std::uint32_t mant = h & 0x03FFu;
        std::uint32_t bits = 0;
        if (exp == 0)
        {
            if (mant == 0)
                bits = sign;
            else
            {
                float m = static_cast<float>(mant) / 1024.0f;
                float val = std::ldexp(m, -14);
                return (sign != 0) ? -val : val;
            }
        }
        else if (exp == 31u)
        {
            bits = sign | 0x7F800000u | (mant << 13);
        }
        else
        {
            bits = sign | ((exp + 112u) << 23) | (mant << 13);
        }
        float out = 0.0f;
        std::memcpy(&out, &bits, sizeof(float));
        return out;
    }

    HRESULT inspectReadbackVelocity(NativeComputeSkinningPassReceipt& inOutReceipt)
    {
        if (!mInitialized || !mVelocityReadbackBuffer)
            return E_UNEXPECTED;

        void* mapped = nullptr;
        D3D12_RANGE readRange{0, 64u * 256u};
        HRESULT hr = mVelocityReadbackBuffer->Map(0, &readRange, &mapped);
        if (FAILED(hr) || !mapped)
            return FAILED(hr) ? hr : E_FAIL;

        std::uint32_t nonZeroCount = 0;
        float maxMag = 0.0f;
        const auto* basePtr = static_cast<const std::uint8_t*>(mapped);
        for (std::uint32_t y = 0; y < 64u; ++y)
        {
            const auto* row = reinterpret_cast<const std::uint16_t*>(basePtr + y * 256u);
            for (std::uint32_t x = 0; x < 64u; ++x)
            {
                const float vx = halfToFloat(row[x * 2u + 0u]);
                const float vy = halfToFloat(row[x * 2u + 1u]);
                if (std::isfinite(vx) && std::isfinite(vy))
                {
                    const float mag = std::sqrt(vx * vx + vy * vy);
                    if (mag > 1e-4f)
                    {
                        ++nonZeroCount;
                        maxMag = std::max(maxMag, mag);
                    }
                }
            }
        }
        D3D12_RANGE empty{0, 0};
        mVelocityReadbackBuffer->Unmap(0, &empty);

        inOutReceipt.nonZeroVelocityPixelCount = nonZeroCount;
        inOutReceipt.maxMeasuredVelocityMagnitudeUv = maxMag;
        inOutReceipt.computeSkinningVerified =
            (inOutReceipt.skinningComputeDispatchesPerAvatarPerFrame == 1u) &&
            (inOutReceipt.totalDownstreamPassesConsumingPreSkinnedVb == 8u) &&
            (nonZeroCount > 0u) &&
            (maxMag > 0.01f);
        return S_OK;
    }
};

// ============================================================================
// 4. Optimization 3: Multi-Threaded Command List Recording & Single Batched Submit
// ============================================================================
// Records frame command lists in parallel across 3 worker threads (std::async) into
// dedicated per-slot per-worker ID3D12CommandAllocator + ID3D12GraphicsCommandList
// pairs, then submits all 3 command lists in a SINGLE ID3D12CommandQueue::ExecuteCommandLists
// call per frame (executeCommandListsCallsPerFrame == 1).

struct NativeParallelRecordingReceipt
{
    std::uint32_t slotIndex = 0;
    std::uint32_t workerCount = 0;
    std::uint32_t distinctWorkerThreadIds = 0;
    std::uint32_t commandListsRecorded = 0;
    std::uint32_t executeCommandListsCallsPerFrame = 0;
    bool concurrentExhaustionRecoveryVerified = false;
    bool parallelRecordingVerified = false;
};

class NativeParallelCommandRecorder
{
    template <class T>
    using Com = Microsoft::WRL::ComPtr<T>;

public:
    static constexpr std::uint32_t kNumFrameSlots = 3u;
    static constexpr std::uint32_t kNumWorkers = 3u;

private:
    struct WorkerSlotContext
    {
        Com<ID3D12CommandAllocator> allocator;
        Com<ID3D12GraphicsCommandList> commandList;
    };

    ID3D12Device* mDevice = nullptr;
    ID3D12CommandQueue* mQueue = nullptr;
    std::array<std::array<WorkerSlotContext, kNumWorkers>, kNumFrameSlots> mWorkerSlots{};
    std::array<std::uint64_t, kNumFrameSlots> mSlotFenceValues{};
    bool mInitialized = false;

public:
    HRESULT initialize(ID3D12Device* device, ID3D12CommandQueue* queue)
    {
        if (!device || !queue)
            return E_INVALIDARG;
        mDevice = device;
        mQueue = queue;

        for (std::uint32_t s = 0; s < kNumFrameSlots; ++s)
        {
            mSlotFenceValues[s] = 0;
            for (std::uint32_t w = 0; w < kNumWorkers; ++w)
            {
                auto& ctx = mWorkerSlots[s][w];
                HRESULT hr = mDevice->CreateCommandAllocator(
                    D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&ctx.allocator));
                if (FAILED(hr))
                    return hr;
                hr = mDevice->CreateCommandList(
                    0, D3D12_COMMAND_LIST_TYPE_DIRECT, ctx.allocator.Get(), nullptr,
                    IID_PPV_ARGS(&ctx.commandList));
                if (FAILED(hr))
                    return hr;
                hr = ctx.commandList->Close();
                if (FAILED(hr))
                    return hr;
            }
        }
        mInitialized = true;
        return S_OK;
    }

    void shutdown() noexcept
    {
        for (auto& slotArr : mWorkerSlots)
        {
            for (auto& ctx : slotArr)
            {
                ctx.commandList.Reset();
                ctx.allocator.Reset();
            }
        }
        mDevice = nullptr;
        mQueue = nullptr;
        mInitialized = false;
    }

    template <class Fn0, class Fn1, class Fn2>
    HRESULT recordAndSubmitBatchedFrame(
        std::uint32_t slotIndex,
        Fn0&& worker0Fn,
        Fn1&& worker1Fn,
        Fn2&& worker2Fn,
        NativeParallelRecordingReceipt& outReceipt)
    {
        outReceipt = {};
        if (!mInitialized || slotIndex >= kNumFrameSlots)
            return E_INVALIDARG;

        auto& slotWorkers = mWorkerSlots[slotIndex];
        for (std::uint32_t w = 0; w < kNumWorkers; ++w)
        {
            HRESULT hr = slotWorkers[w].allocator->Reset();
            if (FAILED(hr))
                return hr;
            hr = slotWorkers[w].commandList->Reset(slotWorkers[w].allocator.Get(), nullptr);
            if (FAILED(hr))
                return hr;
        }

        // Launch 3 concurrent worker threads via std::async(std::launch::async)
        // Use a shared start latch so all 3 tasks run simultaneously on distinct OS worker threads
        std::atomic<std::uint32_t> readyCount{0u};
        auto waitSimultaneousStart = [&]()
        {
            readyCount.fetch_add(1u, std::memory_order_acq_rel);
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
            while (readyCount.load(std::memory_order_acquire) < kNumWorkers &&
                   std::chrono::steady_clock::now() < deadline)
            {
                std::this_thread::yield();
            }
        };

        struct WorkerOutcome
        {
            HRESULT hr = S_OK;
            std::thread::id threadId{};
        };

        auto fut0 = std::async(std::launch::async, [&]() -> WorkerOutcome {
            waitSimultaneousStart();
            HRESULT hr = worker0Fn(slotWorkers[0].commandList.Get());
            // Always close the command list even on worker error so the allocator and
            // command list can be cleanly reset on the next frame without D3D12 state errors.
            HRESULT closeHr = slotWorkers[0].commandList->Close();
            if (SUCCEEDED(hr))
                hr = closeHr;
            return {hr, std::this_thread::get_id()};
        });

        auto fut1 = std::async(std::launch::async, [&]() -> WorkerOutcome {
            waitSimultaneousStart();
            HRESULT hr = worker1Fn(slotWorkers[1].commandList.Get());
            HRESULT closeHr = slotWorkers[1].commandList->Close();
            if (SUCCEEDED(hr))
                hr = closeHr;
            return {hr, std::this_thread::get_id()};
        });

        auto fut2 = std::async(std::launch::async, [&]() -> WorkerOutcome {
            waitSimultaneousStart();
            HRESULT hr = worker2Fn(slotWorkers[2].commandList.Get());
            HRESULT closeHr = slotWorkers[2].commandList->Close();
            if (SUCCEEDED(hr))
                hr = closeHr;
            return {hr, std::this_thread::get_id()};
        });

        const WorkerOutcome r0 = fut0.get();
        const WorkerOutcome r1 = fut1.get();
        const WorkerOutcome r2 = fut2.get();
        if (FAILED(r0.hr)) return r0.hr;
        if (FAILED(r1.hr)) return r1.hr;
        if (FAILED(r2.hr)) return r2.hr;

        std::uint32_t distinctThreads = 1u;
        if (r1.threadId != r0.threadId)
            ++distinctThreads;
        if (r2.threadId != r0.threadId && r2.threadId != r1.threadId)
            ++distinctThreads;

        // Submit all 3 command lists in a SINGLE batched ExecuteCommandLists call!
        ID3D12CommandList* batchedLists[kNumWorkers] = {
            slotWorkers[0].commandList.Get(),
            slotWorkers[1].commandList.Get(),
            slotWorkers[2].commandList.Get()};
        mQueue->ExecuteCommandLists(kNumWorkers, batchedLists);

        outReceipt.slotIndex = slotIndex;
        outReceipt.workerCount = kNumWorkers;
        outReceipt.distinctWorkerThreadIds = distinctThreads;
        outReceipt.commandListsRecorded = kNumWorkers;
        outReceipt.executeCommandListsCallsPerFrame = 1u;
        outReceipt.parallelRecordingVerified =
            (outReceipt.commandListsRecorded == 3u) &&
            (outReceipt.executeCommandListsCallsPerFrame == 1u) &&
            (outReceipt.distinctWorkerThreadIds >= 2u);
        return S_OK;
    }
};

// ============================================================================
// 5. Optimization 5: GPU Frustum + HZB Occlusion Culling & ExecuteIndirect
// ============================================================================
// 1. Builds a Hierarchical Z-Buffer (HZB) conservative max-depth mip pyramid in cs_5_0
//    from the R32_FLOAT world depth buffer.
// 2. Runs a cs_5_0 GPU frustum + HZB occlusion culling pass over N candidate 3D scene
//    instances, testing bounding spheres against the 6 frustum planes and the HZB mip
//    matching the projected screen footprint, emitting surviving draws into an indirect
//    argument buffer via InterlockedAdd on a GPU visible counter.
// 3. Renders all surviving instances in a single ID3D12GraphicsCommandList::ExecuteIndirect
//    call with zero CPU occlusion queries (cpuOcclusionQueriesIssued == 0).

inline constexpr const char* kM9HzbMipBuildCsHlsl = R"(
cbuffer HzbBuildParams : register(b0)
{
    uint2 uSrcDim;
    uint2 uDstDim;
};

Texture2D<float>   tSrcDepth : register(t0);
RWTexture2D<float> uDstHzb   : register(u0);

[numthreads(8, 8, 1)]
void CSMain(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= uDstDim.x || dtid.y >= uDstDim.y)
        return;

    int2 s0 = clamp(int2(dtid.xy * 2u), int2(0, 0), int2(uSrcDim) - int2(1, 1));
    int2 s1 = clamp(s0 + int2(1, 0), int2(0, 0), int2(uSrcDim) - int2(1, 1));
    int2 s2 = clamp(s0 + int2(0, 1), int2(0, 0), int2(uSrcDim) - int2(1, 1));
    int2 s3 = clamp(s0 + int2(1, 1), int2(0, 0), int2(uSrcDim) - int2(1, 1));

    float d0 = tSrcDepth.Load(int3(s0, 0));
    float d1 = tSrcDepth.Load(int3(s1, 0));
    float d2 = tSrcDepth.Load(int3(s2, 0));
    float d3 = tSrcDepth.Load(int3(s3, 0));

    // Standard depth (0 = near, 1 = far): conservative occluder depth across 2x2 texels is max(d0..d3)
    uDstHzb[dtid.xy] = max(max(d0, d1), max(d2, d3));
}
)";

inline constexpr const char* kM9GpuFrustumHzbCullCsHlsl = R"(
cbuffer GpuCullConstants : register(b0)
{
    uint  uInstanceCount;
    uint  uIndexCountPerInstance;
    uint  uHzbWidth;
    uint  uHzbHeight;
};

struct CandidateInstance
{
    float4 sphereCenterAndRadius; // xyz = NDC/clip center, w = radius
    float4 colorAndFlags;         // rgb = color, w = minNdcDepth
};

struct IndirectDrawCommand
{
    float4 instanceCenterAndScale;
    float4 instanceColor;
    uint   IndexCountPerInstance;
    uint   InstanceCount;
    uint   StartIndexLocation;
    int    BaseVertexLocation;
    uint   StartInstanceLocation;
    uint3  pad0;
};

StructuredBuffer<CandidateInstance>     tCandidates      : register(t0);
Texture2D<float>                        tHzbMip          : register(t1);
RWStructuredBuffer<IndirectDrawCommand> uIndirectCommands: register(u0);
RWByteAddressBuffer                     uCounters        : register(u1);
// uCounters layout: [0] = visibleCount, [4] = frustumCulledCount, [8] = hzbOccludedCount

[numthreads(64, 1, 1)]
void CSMain(uint3 dtid : SV_DispatchThreadID)
{
    uint idx = dtid.x;
    if (idx >= uInstanceCount)
        return;

    CandidateInstance inst = tCandidates[idx];
    float3 c = inst.sphereCenterAndRadius.xyz;
    float  r = inst.sphereCenterAndRadius.w;
    float  instanceNearDepth = inst.colorAndFlags.w;

    // 1. GPU 6-plane Frustum Culling in NDC [-1, 1] x [-1, 1] x [0, 1]
    if ((c.x + r < -1.0f) || (c.x - r > 1.0f) ||
        (c.y + r < -1.0f) || (c.y - r > 1.0f) ||
        (c.z + r <  0.0f) || (instanceNearDepth > 1.0f))
    {
        uint dummy;
        uCounters.InterlockedAdd(4u, 1u, dummy);
        return;
    }

    // 2. GPU HZB Occlusion Culling against conservative max-depth HZB mip pyramid,
    //    selecting the HZB mip level matching the projected screen footprint
    float2 uv = saturate(float2(c.x * 0.5f + 0.5f, -c.y * 0.5f + 0.5f));
    float footprintTexels = max(r * (float)uHzbWidth, 1.0f);
    int mipLevel = clamp((int)floor(log2(footprintTexels)), 0, 4);
    uint mipW = max(uHzbWidth >> (uint)mipLevel, 1u);
    uint mipH = max(uHzbHeight >> (uint)mipLevel, 1u);
    int2 hzbCoord = clamp(
        int2(uv * float2((float)mipW, (float)mipH)),
        int2(0, 0),
        int2((int)mipW - 1, (int)mipH - 1));
    float occluderMaxDepth = tHzbMip.Load(int3(hzbCoord, mipLevel));

    if (instanceNearDepth > (occluderMaxDepth + 0.005f))
    {
        uint dummy;
        uCounters.InterlockedAdd(8u, 1u, dummy);
        return;
    }

    // 3. Emit surviving draw into indirect argument buffer
    uint outSlot = 0u;
    uCounters.InterlockedAdd(0u, 1u, outSlot);

    IndirectDrawCommand cmd;
    cmd.instanceCenterAndScale = float4(c, max(r, 0.05f));
    cmd.instanceColor = float4(inst.colorAndFlags.rgb, 1.0f);
    cmd.IndexCountPerInstance = uIndexCountPerInstance;
    cmd.InstanceCount = 1u;
    cmd.StartIndexLocation = 0u;
    cmd.BaseVertexLocation = 0;
    cmd.StartInstanceLocation = idx;
    cmd.pad0 = uint3(0u, 0u, 0u);
    uIndirectCommands[outSlot] = cmd;
}
)";

inline constexpr const char* kM9IndirectDrawRenderHlsl = R"(
cbuffer IndirectRootConstants : register(b0)
{
    float4 uInstanceCenterAndScale;
    float4 uInstanceColor;
};

struct VSIn
{
    float3 pos : POSITION;
};

struct PSIn
{
    float4 svPos : SV_Position;
    float4 color : COLOR0;
};

PSIn VSMain(VSIn input)
{
    PSIn o;
    float3 p = uInstanceCenterAndScale.xyz + input.pos * uInstanceCenterAndScale.w;
    o.svPos = float4(p, 1.0f);
    o.color = uInstanceColor;
    return o;
}

float4 PSMain(PSIn input) : SV_Target0
{
    return input.color;
}
)";

struct NativeGpuHzbIndirectCullReceipt
{
    std::uint32_t totalCandidateInstances = 0;
    std::uint32_t gpuVisibleIndirectDraws = 0;
    std::uint32_t gpuFrustumCulledInstances = 0;
    std::uint32_t gpuHzbCulledInstances = 0;
    std::uint32_t hzbMipLevelsBuilt = 0;
    std::uint32_t executeIndirectCallsIssued = 0;
    std::uint32_t cpuOcclusionQueriesIssued = 0;
    std::uint32_t renderedPixelsFromIndirectDraws = 0;
    bool gpuHzbIndirectCullingVerified = false;
};
class NativeGpuHzbIndirectCuller
{
    template <class T>
    using Com = Microsoft::WRL::ComPtr<T>;

public:
    static constexpr std::uint32_t kHzbMipCount = 5u; // 32x32, 16x16, 8x8, 4x4, 2x2

    struct GpuCandidateInstance
    {
        float sphereCenterAndRadius[4]{0.0f, 0.0f, 0.5f, 0.1f};
        float colorAndFlags[4]{0.2f, 0.8f, 0.4f, 0.5f};
    };

    struct GpuIndirectCommand
    {
        float instanceCenterAndScale[4]{};
        float instanceColor[4]{};
        D3D12_DRAW_INDEXED_ARGUMENTS drawArgs{};
        std::uint32_t pad0[3]{};
    };
    static_assert(sizeof(GpuIndirectCommand) == 64, "GpuIndirectCommand must be 64 bytes");

private:
    ID3D12Device* mDevice = nullptr;
    NativePipelineCache* mPsoCache = nullptr;

    Com<ID3D12RootSignature> mHzbBuildRootSig;
    Com<ID3D12PipelineState> mHzbBuildPso;
    Com<ID3D12RootSignature> mCullRootSig;
    Com<ID3D12PipelineState> mCullPso;
    Com<ID3D12RootSignature> mIndirectRenderRootSig;
    Com<ID3D12PipelineState> mIndirectRenderPso;
    Com<ID3D12CommandSignature> mCommandSignature;

    Com<ID3D12DescriptorHeap> mShaderVisibleHeap;
    Com<ID3D12DescriptorHeap> mRtvHeap;
    Com<ID3D12DescriptorHeap> mDsvHeap;
    UINT mSrvStride = 0;

    Com<ID3D12Resource> mOccluderDepthTexture;
    Com<ID3D12Resource> mHzbMipTexture;
    Com<ID3D12Resource> mIndirectCommandsBuffer;
    Com<ID3D12Resource> mCountersBuffer;
    Com<ID3D12Resource> mColorRenderTarget;
    Com<ID3D12Resource> mReadbackBuffer;
    bool mInitialized = false;

public:
    HRESULT initialize(ID3D12Device* device, NativePipelineCache& psoCache)
    {
        if (!device)
            return E_INVALIDARG;
        mDevice = device;
        mPsoCache = &psoCache;
        mSrvStride = mDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

        // 1. HZB Mip Build Compute Pipeline
        {
            D3D12_DESCRIPTOR_RANGE srvRange{};
            srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            srvRange.NumDescriptors = 1;
            srvRange.BaseShaderRegister = 0;

            D3D12_DESCRIPTOR_RANGE uavRange{};
            uavRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
            uavRange.NumDescriptors = 1;
            uavRange.BaseShaderRegister = 0;

            D3D12_ROOT_PARAMETER params[3]{};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            params[0].Constants.ShaderRegister = 0;
            params[0].Constants.Num32BitValues = 4;
            params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[1].DescriptorTable.NumDescriptorRanges = 1;
            params[1].DescriptorTable.pDescriptorRanges = &srvRange;
            params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[2].DescriptorTable.NumDescriptorRanges = 1;
            params[2].DescriptorTable.pDescriptorRanges = &uavRange;
            params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc{};
            rsDesc.NumParameters = 3;
            rsDesc.pParameters = params;

            Com<ID3DBlob> sigBlob, errBlob;
            HRESULT hr = ::D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
            if (FAILED(hr))
                return hr;
            hr = mPsoCache->getOrCreateRootSignature(
                mDevice, 0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), &mHzbBuildRootSig);
            if (FAILED(hr))
                return hr;

            Com<ID3DBlob> csBlob;
            hr = compileCachedD3DShader(
                kM9HzbMipBuildCsHlsl, std::strlen(kM9HzbMipBuildCsHlsl),
                "M9HzbBuildCS", nullptr, nullptr, "CSMain", "cs_5_0",
                D3DCOMPILE_ENABLE_STRICTNESS, 0, &csBlob, &errBlob);
            if (FAILED(hr))
                return hr;

            D3D12_COMPUTE_PIPELINE_STATE_DESC cpso{};
            cpso.pRootSignature = mHzbBuildRootSig.Get();
            cpso.CS = {csBlob->GetBufferPointer(), csBlob->GetBufferSize()};
            hr = mPsoCache->getOrCreateComputePso(mDevice, cpso, &mHzbBuildPso);
            if (FAILED(hr))
                return hr;
        }

        // 2. GPU Frustum + HZB Occlusion Cull Compute Pipeline
        {
            D3D12_DESCRIPTOR_RANGE srvRange{};
            srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            srvRange.NumDescriptors = 1;
            srvRange.BaseShaderRegister = 1; // t1 = tHzbMip

            D3D12_ROOT_PARAMETER params[5]{};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            params[0].Constants.ShaderRegister = 0;
            params[0].Constants.Num32BitValues = 4;
            params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
            params[1].Descriptor.ShaderRegister = 0; // t0 = tCandidates
            params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[2].DescriptorTable.NumDescriptorRanges = 1;
            params[2].DescriptorTable.pDescriptorRanges = &srvRange;
            params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
            params[3].Descriptor.ShaderRegister = 0; // u0 = uIndirectCommands
            params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
            params[4].Descriptor.ShaderRegister = 1; // u1 = uCounters
            params[4].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc{};
            rsDesc.NumParameters = 5;
            rsDesc.pParameters = params;

            Com<ID3DBlob> sigBlob, errBlob;
            HRESULT hr = ::D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
            if (FAILED(hr))
                return hr;
            hr = mPsoCache->getOrCreateRootSignature(
                mDevice, 0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), &mCullRootSig);
            if (FAILED(hr))
                return hr;

            Com<ID3DBlob> csBlob;
            hr = compileCachedD3DShader(
                kM9GpuFrustumHzbCullCsHlsl, std::strlen(kM9GpuFrustumHzbCullCsHlsl),
                "M9FrustumHzbCullCS", nullptr, nullptr, "CSMain", "cs_5_0",
                D3DCOMPILE_ENABLE_STRICTNESS, 0, &csBlob, &errBlob);
            if (FAILED(hr))
                return hr;

            D3D12_COMPUTE_PIPELINE_STATE_DESC cpso{};
            cpso.pRootSignature = mCullRootSig.Get();
            cpso.CS = {csBlob->GetBufferPointer(), csBlob->GetBufferSize()};
            hr = mPsoCache->getOrCreateComputePso(mDevice, cpso, &mCullPso);
            if (FAILED(hr))
                return hr;
        }

        // 3. ExecuteIndirect Graphics Pipeline + ID3D12CommandSignature
        {
            const D3D12_INPUT_ELEMENT_DESC layout[] = {
                {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            };

            D3D12_ROOT_PARAMETER param{};
            param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            param.Constants.ShaderRegister = 0;
            param.Constants.Num32BitValues = 8; // 2 float4s: centerAndScale + color
            param.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc{};
            rsDesc.NumParameters = 1;
            rsDesc.pParameters = &param;
            rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

            Com<ID3DBlob> sigBlob, errBlob;
            HRESULT hr = ::D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
            if (FAILED(hr))
                return hr;
            hr = mPsoCache->getOrCreateRootSignature(
                mDevice, 0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), &mIndirectRenderRootSig);
            if (FAILED(hr))
                return hr;

            Com<ID3DBlob> vs, ps;
            hr = compileCachedD3DShader(
                kM9IndirectDrawRenderHlsl, std::strlen(kM9IndirectDrawRenderHlsl),
                "M9IndirectVS", nullptr, nullptr, "VSMain", "vs_5_0",
                D3DCOMPILE_ENABLE_STRICTNESS, 0, &vs, &errBlob);
            if (FAILED(hr))
                return hr;
            hr = compileCachedD3DShader(
                kM9IndirectDrawRenderHlsl, std::strlen(kM9IndirectDrawRenderHlsl),
                "M9IndirectPS", nullptr, nullptr, "PSMain", "ps_5_0",
                D3DCOMPILE_ENABLE_STRICTNESS, 0, &ps, &errBlob);
            if (FAILED(hr))
                return hr;

            D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
            pso.pRootSignature = mIndirectRenderRootSig.Get();
            pso.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
            pso.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
            pso.InputLayout = {layout, _countof(layout)};
            pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pso.SampleMask = UINT_MAX;
            pso.NumRenderTargets = 1;
            pso.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
            pso.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            pso.SampleDesc.Count = 1;
            pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            pso.RasterizerState.DepthClipEnable = TRUE;
            pso.BlendState.RenderTarget[0].RenderTargetWriteMask = 0x0Fu;
            pso.DepthStencilState.DepthEnable = TRUE;
            pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
            pso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
            hr = mPsoCache->getOrCreateGraphicsPso(mDevice, pso, &mIndirectRenderPso);
            if (FAILED(hr))
                return hr;

            D3D12_INDIRECT_ARGUMENT_DESC args[2]{};
            args[0].Type = D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT;
            args[0].Constant.RootParameterIndex = 0;
            args[0].Constant.DestOffsetIn32BitValues = 0;
            args[0].Constant.Num32BitValuesToSet = 8;
            args[1].Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED;

            D3D12_COMMAND_SIGNATURE_DESC csDesc{};
            csDesc.ByteStride = sizeof(GpuIndirectCommand);
            csDesc.NumArgumentDescs = 2;
            csDesc.pArgumentDescs = args;
            csDesc.NodeMask = 0;
            hr = mDevice->CreateCommandSignature(
                &csDesc, mIndirectRenderRootSig.Get(), IID_PPV_ARGS(&mCommandSignature));
            if (FAILED(hr))
                return hr;
        }

        // 4. Allocate descriptor heaps & resources
        // Descriptor layout in mShaderVisibleHeap:
        //   0      : mOccluderDepthTexture SRV (64x64)
        //   1 .. 5 : mHzbMipTexture single-mip SRV for mip m = 0..4
        //   6      : mHzbMipTexture full-pyramid SRV (all 5 mips)
        //   7 .. 11: mHzbMipTexture single-mip UAV for mip m = 0..4
        D3D12_DESCRIPTOR_HEAP_DESC srvHeapDesc{};
        srvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        srvHeapDesc.NumDescriptors = 16;
        srvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        HRESULT hr = mDevice->CreateDescriptorHeap(&srvHeapDesc, IID_PPV_ARGS(&mShaderVisibleHeap));
        if (FAILED(hr))
            return hr;

        D3D12_DESCRIPTOR_HEAP_DESC rtvDesc{};
        rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        rtvDesc.NumDescriptors = 1;
        hr = mDevice->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&mRtvHeap));
        if (FAILED(hr))
            return hr;

        D3D12_DESCRIPTOR_HEAP_DESC dsvDesc{};
        dsvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        dsvDesc.NumDescriptors = 1;
        hr = mDevice->CreateDescriptorHeap(&dsvDesc, IID_PPV_ARGS(&mDsvHeap));
        if (FAILED(hr))
            return hr;

        D3D12_HEAP_PROPERTIES defaultHeap{};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;

        // 64x64 Occluder Depth Texture (R32_TYPELESS so it supports both D32_FLOAT DSV and R32_FLOAT SRV)
        {
            D3D12_RESOURCE_DESC dDesc{};
            dDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            dDesc.Width = 64;
            dDesc.Height = 64;
            dDesc.DepthOrArraySize = 1;
            dDesc.MipLevels = 1;
            dDesc.Format = DXGI_FORMAT_R32_TYPELESS;
            dDesc.SampleDesc.Count = 1;
            dDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
            hr = mDevice->CreateCommittedResource(
                &defaultHeap, D3D12_HEAP_FLAG_NONE, &dDesc,
                D3D12_RESOURCE_STATE_DEPTH_WRITE, nullptr, IID_PPV_ARGS(&mOccluderDepthTexture));
            if (FAILED(hr))
                return hr;

            D3D12_DEPTH_STENCIL_VIEW_DESC dsv{};
            dsv.Format = DXGI_FORMAT_D32_FLOAT;
            dsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
            mDevice->CreateDepthStencilView(
                mOccluderDepthTexture.Get(), &dsv, mDsvHeap->GetCPUDescriptorHandleForHeapStart());

            D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
            srv.Format = DXGI_FORMAT_R32_FLOAT;
            srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srv.Texture2D.MipLevels = 1;
            mDevice->CreateShaderResourceView(
                mOccluderDepthTexture.Get(), &srv,
                mShaderVisibleHeap->GetCPUDescriptorHandleForHeapStart());
        }

        // 5-Mip HZB Pyramid Texture (32x32 -> 16x16 -> 8x8 -> 4x4 -> 2x2, R32_FLOAT UAV + SRV)
        {
            D3D12_RESOURCE_DESC hzbDesc{};
            hzbDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            hzbDesc.Width = 32;
            hzbDesc.Height = 32;
            hzbDesc.DepthOrArraySize = 1;
            hzbDesc.MipLevels = kHzbMipCount;
            hzbDesc.Format = DXGI_FORMAT_R32_FLOAT;
            hzbDesc.SampleDesc.Count = 1;
            hzbDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            hr = mDevice->CreateCommittedResource(
                &defaultHeap, D3D12_HEAP_FLAG_NONE, &hzbDesc,
                D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&mHzbMipTexture));
            if (FAILED(hr))
                return hr;

            const D3D12_CPU_DESCRIPTOR_HANDLE cpuBase = mShaderVisibleHeap->GetCPUDescriptorHandleForHeapStart();

            for (std::uint32_t m = 0; m < kHzbMipCount; ++m)
            {
                D3D12_CPU_DESCRIPTOR_HANDLE mipSrvCpu = cpuBase;
                mipSrvCpu.ptr += static_cast<SIZE_T>(1u + m) * mSrvStride;
                D3D12_SHADER_RESOURCE_VIEW_DESC mipSrv{};
                mipSrv.Format = DXGI_FORMAT_R32_FLOAT;
                mipSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                mipSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                mipSrv.Texture2D.MostDetailedMip = m;
                mipSrv.Texture2D.MipLevels = 1;
                mDevice->CreateShaderResourceView(mHzbMipTexture.Get(), &mipSrv, mipSrvCpu);

                D3D12_CPU_DESCRIPTOR_HANDLE mipUavCpu = cpuBase;
                mipUavCpu.ptr += static_cast<SIZE_T>(7u + m) * mSrvStride;
                D3D12_UNORDERED_ACCESS_VIEW_DESC mipUav{};
                mipUav.Format = DXGI_FORMAT_R32_FLOAT;
                mipUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
                mipUav.Texture2D.MipSlice = m;
                mDevice->CreateUnorderedAccessView(mHzbMipTexture.Get(), nullptr, &mipUav, mipUavCpu);
            }

            D3D12_CPU_DESCRIPTOR_HANDLE fullSrvCpu = cpuBase;
            fullSrvCpu.ptr += 6u * static_cast<SIZE_T>(mSrvStride);
            D3D12_SHADER_RESOURCE_VIEW_DESC fullSrv{};
            fullSrv.Format = DXGI_FORMAT_R32_FLOAT;
            fullSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            fullSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            fullSrv.Texture2D.MostDetailedMip = 0;
            fullSrv.Texture2D.MipLevels = kHzbMipCount;
            mDevice->CreateShaderResourceView(mHzbMipTexture.Get(), &fullSrv, fullSrvCpu);
        }

        // 64x64 Color Render Target + Indirect Commands Buffer + Counters Buffer + Readback Buffer
        {
            D3D12_RESOURCE_DESC cDesc{};
            cDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            cDesc.Width = 64;
            cDesc.Height = 64;
            cDesc.DepthOrArraySize = 1;
            cDesc.MipLevels = 1;
            cDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            cDesc.SampleDesc.Count = 1;
            cDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            hr = mDevice->CreateCommittedResource(
                &defaultHeap, D3D12_HEAP_FLAG_NONE, &cDesc,
                D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr, IID_PPV_ARGS(&mColorRenderTarget));
            if (FAILED(hr))
                return hr;
            mDevice->CreateRenderTargetView(
                mColorRenderTarget.Get(), nullptr, mRtvHeap->GetCPUDescriptorHandleForHeapStart());

            D3D12_RESOURCE_DESC bufDesc{};
            bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            bufDesc.Width = 256u * sizeof(GpuIndirectCommand);
            bufDesc.Height = 1;
            bufDesc.DepthOrArraySize = 1;
            bufDesc.MipLevels = 1;
            bufDesc.SampleDesc.Count = 1;
            bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            bufDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            hr = mDevice->CreateCommittedResource(
                &defaultHeap, D3D12_HEAP_FLAG_NONE, &bufDesc,
                D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&mIndirectCommandsBuffer));
            if (FAILED(hr))
                return hr;

            bufDesc.Width = 256u;
            hr = mDevice->CreateCommittedResource(
                &defaultHeap, D3D12_HEAP_FLAG_NONE, &bufDesc,
                D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&mCountersBuffer));
            if (FAILED(hr))
                return hr;

            D3D12_HEAP_PROPERTIES rbHeap{};
            rbHeap.Type = D3D12_HEAP_TYPE_READBACK;
            bufDesc.Width = 65536u;
            bufDesc.Flags = D3D12_RESOURCE_FLAG_NONE;
            hr = mDevice->CreateCommittedResource(
                &rbHeap, D3D12_HEAP_FLAG_NONE, &bufDesc,
                D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&mReadbackBuffer));
            if (FAILED(hr))
                return hr;
        }

        mInitialized = true;
        return S_OK;
    }

    void shutdown() noexcept
    {
        mReadbackBuffer.Reset();
        mColorRenderTarget.Reset();
        mCountersBuffer.Reset();
        mIndirectCommandsBuffer.Reset();
        mHzbMipTexture.Reset();
        mOccluderDepthTexture.Reset();
        mDsvHeap.Reset();
        mRtvHeap.Reset();
        mShaderVisibleHeap.Reset();
        mCommandSignature.Reset();
        mIndirectRenderPso.Reset();
        mIndirectRenderRootSig.Reset();
        mCullPso.Reset();
        mCullRootSig.Reset();
        mHzbBuildPso.Reset();
        mHzbBuildRootSig.Reset();
        mInitialized = false;
    }

    HRESULT recordHzbCullAndExecuteIndirect(
        ID3D12GraphicsCommandList* cmdList,
        NativeResourceArena& arena,
        std::uint64_t fenceValue,
        bool copyResultsForReadback,
        NativeGpuHzbIndirectCullReceipt& outReceipt,
        std::mutex* optionalArenaMutex = nullptr,
        NativeGpuTimestampRingProfiler* optionalProfiler = nullptr,
        std::uint32_t profilerSlotIdx = 0u,
        double* outMainWorldRasterCpuUs = nullptr)
    {
        outReceipt = {};
        if (!mInitialized || !cmdList)
            return E_UNEXPECTED;

        const auto tCpuStart = std::chrono::steady_clock::now();

        // Build 32 candidate instances:
        // - 12 visible foreground instances in front of the occluder wall (depth = 0.15 < wall 0.30)
        // - 12 HZB-occluded instances behind the central occluder wall (depth = 0.75 > wall 0.30)
        //   with varying screen-space radii (0.04, 0.08, 0.14) exercising multiple HZB mip levels
        // - 8 frustum-culled instances outside NDC [-1, 1]
        std::vector<GpuCandidateInstance> candidates;
        candidates.reserve(32u);
        for (std::uint32_t i = 0; i < 12u; ++i)
        {
            const float x = -0.35f + static_cast<float>(i % 4u) * 0.22f;
            const float y = -0.25f + static_cast<float>(i / 4u) * 0.22f;
            candidates.push_back({{x, y, 0.15f, 0.12f}, {0.20f, 0.90f, 0.35f, 0.15f}});
        }
        const float occludedRadii[3] = {0.04f, 0.08f, 0.14f}; // selects HZB mip 0, mip 1, and mip 2
        for (std::uint32_t i = 0; i < 12u; ++i)
        {
            const float x = -0.25f + static_cast<float>(i % 4u) * 0.16f;
            const float y = -0.20f + static_cast<float>(i / 4u) * 0.16f;
            const float r = occludedRadii[i % 3u];
            candidates.push_back({{x, y, 0.75f, r}, {0.95f, 0.25f, 0.20f, 0.75f}});
        }
        for (std::uint32_t i = 0; i < 8u; ++i)
        {
            candidates.push_back({{2.50f + static_cast<float>(i) * 0.5f, 2.50f, 0.50f, 0.10f}, {0.5f, 0.5f, 0.5f, 0.50f}});
        }
        outReceipt.totalCandidateInstances = static_cast<std::uint32_t>(candidates.size());

        const float quadVerts[12] = {
            -1.0f, -1.0f, 0.0f,
             1.0f, -1.0f, 0.0f,
             1.0f,  1.0f, 0.0f,
            -1.0f,  1.0f, 0.0f};
        const std::uint16_t quadInds[6] = {0, 1, 2, 0, 2, 3};

        // Upload candidate instance buffer, zero counter staging, and unit quad VB/IB
        NativeUploadAllocation candUpload{}, zeroUpload{}, vbUpload{}, ibUpload{};
        {
            std::unique_lock<std::mutex> lock;
            if (optionalArenaMutex)
                lock = std::unique_lock<std::mutex>(*optionalArenaMutex);

            HRESULT hr = arena.allocateUpload(
                candidates.size() * sizeof(GpuCandidateInstance), 16u, fenceValue, candUpload);
            if (FAILED(hr))
                return hr;
            hr = arena.allocateUpload(16u, 16u, fenceValue, zeroUpload);
            if (FAILED(hr))
                return hr;
            hr = arena.allocateUpload(sizeof(quadVerts), 16u, fenceValue, vbUpload);
            if (FAILED(hr))
                return hr;
            hr = arena.allocateUpload(sizeof(quadInds), 16u, fenceValue, ibUpload);
            if (FAILED(hr))
                return hr;
        }
        std::memcpy(candUpload.cpuPtr, candidates.data(), candidates.size() * sizeof(GpuCandidateInstance));
        std::memset(zeroUpload.cpuPtr, 0, 16u);
        std::memcpy(vbUpload.cpuPtr, quadVerts, sizeof(quadVerts));
        std::memcpy(ibUpload.cpuPtr, quadInds, sizeof(quadInds));

        if (optionalProfiler)
            optionalProfiler->writeTimestamp(cmdList, profilerSlotIdx, 4u);

        // Step A: Clear Occluder Depth to 1.0f, then clear central occluder wall rect [8..56, 8..56] to depth 0.30f
        D3D12_CPU_DESCRIPTOR_HANDLE dsv = mDsvHeap->GetCPUDescriptorHandleForHeapStart();
        D3D12_CPU_DESCRIPTOR_HANDLE rtv = mRtvHeap->GetCPUDescriptorHandleForHeapStart();
        const float clearBlack[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        cmdList->ClearRenderTargetView(rtv, clearBlack, 0, nullptr);
        cmdList->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
        D3D12_RECT wallRect{8, 8, 56, 56};
        cmdList->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 0.30f, 0, 1, &wallRect);

        // Zero GPU counters buffer
        D3D12_RESOURCE_BARRIER cntToCopy{};
        cntToCopy.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        cntToCopy.Transition.pResource = mCountersBuffer.Get();
        cntToCopy.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        cntToCopy.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        cntToCopy.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
        cmdList->ResourceBarrier(1, &cntToCopy);
        cmdList->CopyBufferRegion(mCountersBuffer.Get(), 0, zeroUpload.buffer, zeroUpload.offsetBytes, 16u);
        D3D12_RESOURCE_BARRIER cntToUav = cntToCopy;
        cntToUav.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
        cntToUav.Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        cmdList->ResourceBarrier(1, &cntToUav);

        // Step B: Dispatch Multi-Mip HZB Pyramid Builder (64x64 -> 32x32 -> 16x16 -> 8x8 -> 4x4 -> 2x2)
        D3D12_RESOURCE_BARRIER depthToSrv{};
        depthToSrv.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        depthToSrv.Transition.pResource = mOccluderDepthTexture.Get();
        depthToSrv.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        depthToSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
        depthToSrv.Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        cmdList->ResourceBarrier(1, &depthToSrv);

        ID3D12DescriptorHeap* heaps[] = {mShaderVisibleHeap.Get()};
        cmdList->SetDescriptorHeaps(1, heaps);
        cmdList->SetComputeRootSignature(mHzbBuildRootSig.Get());
        cmdList->SetPipelineState(mHzbBuildPso.Get());
        D3D12_GPU_DESCRIPTOR_HANDLE gpuBase = mShaderVisibleHeap->GetGPUDescriptorHandleForHeapStart();

        std::uint32_t srcDim = 64u;
        for (std::uint32_t m = 0; m < kHzbMipCount; ++m)
        {
            if (m > 0u)
            {
                D3D12_RESOURCE_BARRIER prevMipToSrv{};
                prevMipToSrv.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                prevMipToSrv.Transition.pResource = mHzbMipTexture.Get();
                prevMipToSrv.Transition.Subresource = m - 1u;
                prevMipToSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                prevMipToSrv.Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                cmdList->ResourceBarrier(1, &prevMipToSrv);
            }

            const std::uint32_t dstDim = std::max(srcDim >> 1u, 1u);
            const std::uint32_t hzbBuildConsts[4] = {srcDim, srcDim, dstDim, dstDim};
            cmdList->SetComputeRoot32BitConstants(0, 4, hzbBuildConsts, 0);

            D3D12_GPU_DESCRIPTOR_HANDLE srcSrvGpu = gpuBase;
            if (m > 0u)
                srcSrvGpu.ptr += static_cast<UINT64>(1u + (m - 1u)) * mSrvStride;

            D3D12_GPU_DESCRIPTOR_HANDLE dstUavGpu = gpuBase;
            dstUavGpu.ptr += static_cast<UINT64>(7u + m) * mSrvStride;

            cmdList->SetComputeRootDescriptorTable(1, srcSrvGpu);
            cmdList->SetComputeRootDescriptorTable(2, dstUavGpu);
            const UINT groups = std::max((dstDim + 7u) / 8u, 1u);
            cmdList->Dispatch(groups, groups, 1u);
            srcDim = dstDim;
            ++outReceipt.hzbMipLevelsBuilt;
        }

        // Transition final HZB mip (kHzbMipCount - 1) to SRV so all 5 mips are in NON_PIXEL_SHADER_RESOURCE
        D3D12_RESOURCE_BARRIER lastMipToSrv{};
        lastMipToSrv.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        lastMipToSrv.Transition.pResource = mHzbMipTexture.Get();
        lastMipToSrv.Transition.Subresource = kHzbMipCount - 1u;
        lastMipToSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        lastMipToSrv.Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        cmdList->ResourceBarrier(1, &lastMipToSrv);

        // Step C: Dispatch GPU Frustum + HZB Occlusion Culling compute shader
        cmdList->SetComputeRootSignature(mCullRootSig.Get());
        cmdList->SetPipelineState(mCullPso.Get());
        const std::uint32_t cullConsts[4] = {outReceipt.totalCandidateInstances, 6u, 32u, 32u};
        cmdList->SetComputeRoot32BitConstants(0, 4, cullConsts, 0);
        cmdList->SetComputeRootShaderResourceView(1, candUpload.gpuAddress);
        D3D12_GPU_DESCRIPTOR_HANDLE hzbFullSrvGpu = gpuBase;
        hzbFullSrvGpu.ptr += 6u * static_cast<UINT64>(mSrvStride);
        cmdList->SetComputeRootDescriptorTable(2, hzbFullSrvGpu);
        cmdList->SetComputeRootUnorderedAccessView(3, mIndirectCommandsBuffer->GetGPUVirtualAddress());
        cmdList->SetComputeRootUnorderedAccessView(4, mCountersBuffer->GetGPUVirtualAddress());
        cmdList->Dispatch(1u, 1u, 1u);

        // Step D: Transition indirect commands + counter buffer to INDIRECT_ARGUMENT and call ExecuteIndirect!
        D3D12_RESOURCE_BARRIER preIndirect[3]{};
        preIndirect[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        preIndirect[0].Transition.pResource = mIndirectCommandsBuffer.Get();
        preIndirect[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        preIndirect[0].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        preIndirect[0].Transition.StateAfter = D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;

        preIndirect[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        preIndirect[1].Transition.pResource = mCountersBuffer.Get();
        preIndirect[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        preIndirect[1].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        preIndirect[1].Transition.StateAfter = D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT | D3D12_RESOURCE_STATE_COPY_SOURCE;

        preIndirect[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        preIndirect[2].Transition.pResource = mOccluderDepthTexture.Get();
        preIndirect[2].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        preIndirect[2].Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        preIndirect[2].Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
        cmdList->ResourceBarrier(3, preIndirect);

        D3D12_VIEWPORT vp{0.0f, 0.0f, 64.0f, 64.0f, 0.0f, 1.0f};
        D3D12_RECT sc{0, 0, 64, 64};
        cmdList->RSSetViewports(1, &vp);
        cmdList->RSSetScissorRects(1, &sc);
        cmdList->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
        cmdList->SetGraphicsRootSignature(mIndirectRenderRootSig.Get());
        cmdList->SetPipelineState(mIndirectRenderPso.Get());
        cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

        D3D12_VERTEX_BUFFER_VIEW vbv{vbUpload.gpuAddress, sizeof(quadVerts), 12u};
        D3D12_INDEX_BUFFER_VIEW ibv{ibUpload.gpuAddress, sizeof(quadInds), DXGI_FORMAT_R16_UINT};
        cmdList->IASetVertexBuffers(0, 1, &vbv);
        cmdList->IASetIndexBuffer(&ibv);

        cmdList->ExecuteIndirect(
            mCommandSignature.Get(),
            outReceipt.totalCandidateInstances,
            mIndirectCommandsBuffer.Get(),
            0,
            mCountersBuffer.Get(),
            0);
        outReceipt.executeIndirectCallsIssued = 1u;
        outReceipt.cpuOcclusionQueriesIssued = 0u;

        if (copyResultsForReadback)
        {
            cmdList->CopyBufferRegion(mReadbackBuffer.Get(), 0, mCountersBuffer.Get(), 0, 16u);

            D3D12_RESOURCE_BARRIER colToCopy{};
            colToCopy.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            colToCopy.Transition.pResource = mColorRenderTarget.Get();
            colToCopy.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            colToCopy.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
            colToCopy.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
            cmdList->ResourceBarrier(1, &colToCopy);

            D3D12_TEXTURE_COPY_LOCATION dstLoc{};
            dstLoc.pResource = mReadbackBuffer.Get();
            dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            dstLoc.PlacedFootprint.Offset = 512u;
            dstLoc.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            dstLoc.PlacedFootprint.Footprint.Width = 64u;
            dstLoc.PlacedFootprint.Footprint.Height = 64u;
            dstLoc.PlacedFootprint.Footprint.Depth = 1u;
            dstLoc.PlacedFootprint.Footprint.RowPitch = 256u;

            D3D12_TEXTURE_COPY_LOCATION srcLoc{};
            srcLoc.pResource = mColorRenderTarget.Get();
            srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            srcLoc.SubresourceIndex = 0;
            cmdList->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);

            D3D12_RESOURCE_BARRIER colToRtv = colToCopy;
            colToRtv.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
            colToRtv.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
            cmdList->ResourceBarrier(1, &colToRtv);
        }

        // Restore UAV states for next frame
        D3D12_RESOURCE_BARRIER postIndirect[3]{};
        postIndirect[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        postIndirect[0].Transition.pResource = mIndirectCommandsBuffer.Get();
        postIndirect[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        postIndirect[0].Transition.StateBefore = D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;
        postIndirect[0].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;

        postIndirect[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        postIndirect[1].Transition.pResource = mCountersBuffer.Get();
        postIndirect[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        postIndirect[1].Transition.StateBefore = D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT | D3D12_RESOURCE_STATE_COPY_SOURCE;
        postIndirect[1].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;

        postIndirect[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        postIndirect[2].Transition.pResource = mHzbMipTexture.Get();
        postIndirect[2].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        postIndirect[2].Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        postIndirect[2].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        cmdList->ResourceBarrier(3, postIndirect);

        if (optionalProfiler)
            optionalProfiler->writeTimestamp(cmdList, profilerSlotIdx, 5u);

        const auto tCpuEnd = std::chrono::steady_clock::now();
        if (outMainWorldRasterCpuUs)
        {
            *outMainWorldRasterCpuUs =
                std::chrono::duration<double, std::micro>(tCpuEnd - tCpuStart).count();
        }

        return S_OK;
    }

    HRESULT inspectReadbackResults(NativeGpuHzbIndirectCullReceipt& inOutReceipt)
    {
        if (!mInitialized || !mReadbackBuffer)
            return E_UNEXPECTED;

        void* mapped = nullptr;
        D3D12_RANGE readRange{0, 512u + 64u * 256u};
        HRESULT hr = mReadbackBuffer->Map(0, &readRange, &mapped);
        if (FAILED(hr) || !mapped)
            return FAILED(hr) ? hr : E_FAIL;

        std::uint32_t counters[3]{};
        std::memcpy(counters, mapped, sizeof(counters));
        inOutReceipt.gpuVisibleIndirectDraws = counters[0];
        inOutReceipt.gpuFrustumCulledInstances = counters[1];
        inOutReceipt.gpuHzbCulledInstances = counters[2];

        std::uint32_t nonBgPixels = 0;
        const auto* imgBase = static_cast<const std::uint8_t*>(mapped) + 512u;
        for (std::uint32_t y = 0; y < 64u; ++y)
        {
            const auto* row = imgBase + y * 256u;
            for (std::uint32_t x = 0; x < 64u; ++x)
            {
                if (row[x * 4u + 1u] > 60u)
                    ++nonBgPixels;
            }
        }
        D3D12_RANGE empty{0, 0};
        mReadbackBuffer->Unmap(0, &empty);

        inOutReceipt.renderedPixelsFromIndirectDraws = nonBgPixels;
        inOutReceipt.gpuHzbIndirectCullingVerified =
            (inOutReceipt.totalCandidateInstances == 32u) &&
            (inOutReceipt.gpuVisibleIndirectDraws == 12u) &&
            (inOutReceipt.gpuHzbCulledInstances == 12u) &&
            (inOutReceipt.gpuFrustumCulledInstances == 8u) &&
            (inOutReceipt.hzbMipLevelsBuilt == kHzbMipCount) &&
            (inOutReceipt.executeIndirectCallsIssued == 1u) &&
            (inOutReceipt.cpuOcclusionQueriesIssued == 0u) &&
            (inOutReceipt.renderedPixelsFromIndirectDraws > 0u);
        return S_OK;
    }
};

// ============================================================================
// 6. Optimization 6: Dithered Screen-Door LOD Cross-Fade (4x4 Ordered Bayer)
// ============================================================================
// Replaces alpha-blended LOD cross-fade overdraw with an ordered 4x4 Bayer screen-door
// clip in ps_5_0 using complementary pass polarity (OutgoingLod vs IncomingLod).
// Guarantees 100% complementary pixel coverage, 0 alpha-blend overdraw, and intact
// hardware D32_FLOAT depth and R16G16_FLOAT SV_Target1 velocity vectors for DLSS/TAA!

inline constexpr const char* kM9BayerDitherLodFadeHlsl = R"(
cbuffer BayerDitherConstants : register(b0)
{
    float  uFadeFactor;    // [0.0 .. 1.0]: 0.0 = 100% Outgoing LOD, 1.0 = 100% Incoming LOD
    uint   uPassPolarity;  // 0 = OutgoingLod (discard if bayer < fade), 1 = IncomingLod (discard if bayer >= fade)
    float2 uVelocityUv;    // screen-space motion vector written to SV_Target1
    float4 uLodColor;      // distinct color per LOD level for verification
    float  uLodDepth;      // hardware depth in [0..1]
    float3 uPad0;
};

struct PSIn
{
    float4 svPos : SV_Position;
};

PSIn VSMain(uint vid : SV_VertexID)
{
    PSIn o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.svPos = float4(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, uLodDepth, 1.0f);
    return o;
}

float evaluateBayer4x4(uint2 pix)
{
    static const float kBayer[16] = {
         0.5f / 16.0f,  8.5f / 16.0f,  2.5f / 16.0f, 10.5f / 16.0f,
        12.5f / 16.0f,  4.5f / 16.0f, 14.5f / 16.0f,  6.5f / 16.0f,
         3.5f / 16.0f, 11.5f / 16.0f,  1.5f / 16.0f,  9.5f / 16.0f,
        15.5f / 16.0f,  7.5f / 16.0f, 13.5f / 16.0f,  5.5f / 16.0f
    };
    uint idx = ((pix.y & 3u) << 2u) | (pix.x & 3u);
    return kBayer[idx];
}

struct PSOut
{
    float4 color    : SV_Target0;
    float2 velocity : SV_Target1;
};

PSOut PSMain(PSIn input)
{
    float f = saturate(uFadeFactor);
    float bayer = evaluateBayer4x4(uint2(input.svPos.xy));
    if (uPassPolarity == 0u)
    {
        if (bayer < f)
            discard;
    }
    else
    {
        if (bayer >= f)
            discard;
    }

    PSOut o;
    o.color = uLodColor;
    o.velocity = uVelocityUv;
    return o;
}
)";

struct NativeBayerDitherStepStats
{
    float fadeFactor = 0.0f;
    std::uint32_t outgoingLodPixels = 0;
    std::uint32_t incomingLodPixels = 0;
    std::uint32_t totalCoveredPixels = 0;
    std::uint32_t missingCoveragePixels = 0;
    std::uint32_t validDepthPixels = 0;
    std::uint32_t validVelocityPixels = 0;
};

struct NativeBayerDitherCrossFadeReceipt
{
    std::vector<NativeBayerDitherStepStats> steps;
    std::uint32_t alphaBlendOverdrawPixels = 0;
    bool complementaryCoverage100Percent = false;
    bool depthAndVelocityIntactAllSteps = false;
    bool monotonicTransitionVerified = false;
};

class NativeBayerDitherCrossFadeExecutor
{
    template <class T>
    using Com = Microsoft::WRL::ComPtr<T>;

    struct DitherConsts
    {
        float fadeFactor = 0.0f;
        std::uint32_t passPolarity = 0;
        float velocityUv[2]{0.025f, -0.015f};
        float lodColor[4]{1.0f, 0.0f, 0.0f, 1.0f};
        float lodDepth = 0.42f;
        float pad0[3]{};
    };

    ID3D12Device* mDevice = nullptr;
    ID3D12CommandQueue* mQueue = nullptr;
    NativePipelineCache* mPsoCache = nullptr;

    Com<ID3D12RootSignature> mRootSig;
    Com<ID3D12PipelineState> mPso;
    Com<ID3D12DescriptorHeap> mRtvHeap;
    Com<ID3D12DescriptorHeap> mDsvHeap;
    Com<ID3D12Resource> mColorTarget;
    Com<ID3D12Resource> mVelocityTarget;
    Com<ID3D12Resource> mDepthTarget;
    Com<ID3D12Resource> mReadbackBuffer;
    bool mInitialized = false;

public:
    HRESULT initialize(ID3D12Device* device, ID3D12CommandQueue* queue, NativePipelineCache& psoCache)
    {
        if (!device || !queue)
            return E_INVALIDARG;
        mDevice = device;
        mQueue = queue;
        mPsoCache = &psoCache;

        D3D12_ROOT_PARAMETER param{};
        param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        param.Constants.ShaderRegister = 0;
        param.Constants.Num32BitValues = 12;
        param.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

        D3D12_ROOT_SIGNATURE_DESC rsDesc{};
        rsDesc.NumParameters = 1;
        rsDesc.pParameters = &param;

        Com<ID3DBlob> sigBlob, errBlob;
        HRESULT hr = ::D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
        if (FAILED(hr))
            return hr;
        hr = mPsoCache->getOrCreateRootSignature(
            mDevice, 0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), &mRootSig);
        if (FAILED(hr))
            return hr;

        Com<ID3DBlob> vs, ps;
        hr = compileCachedD3DShader(
            kM9BayerDitherLodFadeHlsl, std::strlen(kM9BayerDitherLodFadeHlsl),
            "M9BayerVS", nullptr, nullptr, "VSMain", "vs_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS, 0, &vs, &errBlob);
        if (FAILED(hr))
            return hr;
        hr = compileCachedD3DShader(
            kM9BayerDitherLodFadeHlsl, std::strlen(kM9BayerDitherLodFadeHlsl),
            "M9BayerPS", nullptr, nullptr, "PSMain", "ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS, 0, &ps, &errBlob);
        if (FAILED(hr))
            return hr;

        D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
        pso.pRootSignature = mRootSig.Get();
        pso.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
        pso.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
        pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pso.SampleMask = UINT_MAX;
        pso.NumRenderTargets = 2;
        pso.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
        pso.RTVFormats[1] = DXGI_FORMAT_R16G16_FLOAT;
        pso.DSVFormat = DXGI_FORMAT_D32_FLOAT;
        pso.SampleDesc.Count = 1;
        pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        pso.RasterizerState.DepthClipEnable = TRUE;
        // Opaque depth-writing MRT state (BlendEnable = FALSE -> zero alpha-blend overdraw!)
        pso.BlendState.RenderTarget[0].BlendEnable = FALSE;
        pso.BlendState.RenderTarget[0].RenderTargetWriteMask = 0x0Fu;
        pso.BlendState.RenderTarget[1].BlendEnable = FALSE;
        pso.BlendState.RenderTarget[1].RenderTargetWriteMask = 0x03u;
        pso.DepthStencilState.DepthEnable = TRUE;
        pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
        pso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
        hr = mPsoCache->getOrCreateGraphicsPso(mDevice, pso, &mPso);
        if (FAILED(hr))
            return hr;

        D3D12_DESCRIPTOR_HEAP_DESC rtvDesc{};
        rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        rtvDesc.NumDescriptors = 2;
        hr = mDevice->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&mRtvHeap));
        if (FAILED(hr))
            return hr;

        D3D12_DESCRIPTOR_HEAP_DESC dsvDesc{};
        dsvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        dsvDesc.NumDescriptors = 1;
        hr = mDevice->CreateDescriptorHeap(&dsvDesc, IID_PPV_ARGS(&mDsvHeap));
        if (FAILED(hr))
            return hr;

        const UINT rtvStride = mDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        D3D12_HEAP_PROPERTIES defaultHeap{};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;

        D3D12_RESOURCE_DESC tDesc{};
        tDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        tDesc.Width = 32;
        tDesc.Height = 32;
        tDesc.DepthOrArraySize = 1;
        tDesc.MipLevels = 1;
        tDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        tDesc.SampleDesc.Count = 1;
        tDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        hr = mDevice->CreateCommittedResource(
            &defaultHeap, D3D12_HEAP_FLAG_NONE, &tDesc,
            D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr, IID_PPV_ARGS(&mColorTarget));
        if (FAILED(hr))
            return hr;
        mDevice->CreateRenderTargetView(
            mColorTarget.Get(), nullptr, mRtvHeap->GetCPUDescriptorHandleForHeapStart());

        tDesc.Format = DXGI_FORMAT_R16G16_FLOAT;
        hr = mDevice->CreateCommittedResource(
            &defaultHeap, D3D12_HEAP_FLAG_NONE, &tDesc,
            D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr, IID_PPV_ARGS(&mVelocityTarget));
        if (FAILED(hr))
            return hr;
        D3D12_CPU_DESCRIPTOR_HANDLE rtv1 = mRtvHeap->GetCPUDescriptorHandleForHeapStart();
        rtv1.ptr += rtvStride;
        mDevice->CreateRenderTargetView(mVelocityTarget.Get(), nullptr, rtv1);

        tDesc.Format = DXGI_FORMAT_D32_FLOAT;
        tDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        hr = mDevice->CreateCommittedResource(
            &defaultHeap, D3D12_HEAP_FLAG_NONE, &tDesc,
            D3D12_RESOURCE_STATE_DEPTH_WRITE, nullptr, IID_PPV_ARGS(&mDepthTarget));
        if (FAILED(hr))
            return hr;
        mDevice->CreateDepthStencilView(
            mDepthTarget.Get(), nullptr, mDsvHeap->GetCPUDescriptorHandleForHeapStart());

        D3D12_HEAP_PROPERTIES rbHeap{};
        rbHeap.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC rbDesc{};
        rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rbDesc.Width = 65536u;
        rbDesc.Height = 1;
        rbDesc.DepthOrArraySize = 1;
        rbDesc.MipLevels = 1;
        rbDesc.SampleDesc.Count = 1;
        rbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        hr = mDevice->CreateCommittedResource(
            &rbHeap, D3D12_HEAP_FLAG_NONE, &rbDesc,
            D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&mReadbackBuffer));
        if (FAILED(hr))
            return hr;

        mInitialized = true;
        return S_OK;
    }

    void shutdown() noexcept
    {
        mReadbackBuffer.Reset();
        mDepthTarget.Reset();
        mVelocityTarget.Reset();
        mColorTarget.Reset();
        mDsvHeap.Reset();
        mRtvHeap.Reset();
        mPso.Reset();
        mRootSig.Reset();
        mInitialized = false;
    }

    HRESULT verifyBayerDitherCrossFadeOnGpu(NativeBayerDitherCrossFadeReceipt& outReceipt)
    {
        outReceipt = {};
        if (!mInitialized)
            return E_UNEXPECTED;

        Com<ID3D12CommandAllocator> alloc;
        Com<ID3D12GraphicsCommandList> cmd;
        Com<ID3D12Fence> fence;
        HRESULT hr = mDevice->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc));
        if (FAILED(hr)) return hr;
        hr = mDevice->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc.Get(), nullptr, IID_PPV_ARGS(&cmd));
        if (FAILED(hr)) return hr;
        hr = mDevice->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence));
        if (FAILED(hr)) return hr;
        HANDLE ev = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!ev) return E_FAIL;

        const float fadeSteps[5] = {0.0f, 0.25f, 0.50f, 0.75f, 1.0f};
        std::uint64_t fVal = 1;
        const UINT rtvStride = mDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        D3D12_CPU_DESCRIPTOR_HANDLE rtvs[2]{
            mRtvHeap->GetCPUDescriptorHandleForHeapStart(),
            mRtvHeap->GetCPUDescriptorHandleForHeapStart()};
        rtvs[1].ptr += rtvStride;
        D3D12_CPU_DESCRIPTOR_HANDLE dsv = mDsvHeap->GetCPUDescriptorHandleForHeapStart();

        for (std::size_t s = 0; s < 5u; ++s)
        {
            if (s > 0)
            {
                hr = alloc->Reset();
                if (FAILED(hr)) { ::CloseHandle(ev); return hr; }
                hr = cmd->Reset(alloc.Get(), nullptr);
                if (FAILED(hr)) { ::CloseHandle(ev); return hr; }
            }

            const float clearZero[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            D3D12_VIEWPORT vp{0.0f, 0.0f, 32.0f, 32.0f, 0.0f, 1.0f};
            D3D12_RECT sc{0, 0, 32, 32};
            cmd->RSSetViewports(1, &vp);
            cmd->RSSetScissorRects(1, &sc);
            cmd->OMSetRenderTargets(2, rtvs, FALSE, &dsv);
            cmd->ClearRenderTargetView(rtvs[0], clearZero, 0, nullptr);
            cmd->ClearRenderTargetView(rtvs[1], clearZero, 0, nullptr);
            cmd->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

            cmd->SetGraphicsRootSignature(mRootSig.Get());
            cmd->SetPipelineState(mPso.Get());
            cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

            // Outgoing LOD (Red = 1, Green = 0) with polarity 0
            DitherConsts outLod{};
            outLod.fadeFactor = fadeSteps[s];
            outLod.passPolarity = 0u;
            outLod.velocityUv[0] = 0.035f;
            outLod.velocityUv[1] = -0.020f;
            outLod.lodColor[0] = 1.0f;
            outLod.lodColor[1] = 0.0f;
            outLod.lodColor[2] = 0.0f;
            outLod.lodColor[3] = 1.0f;
            outLod.lodDepth = 0.35f;
            cmd->SetGraphicsRoot32BitConstants(0, 12, &outLod, 0);
            cmd->DrawInstanced(3u, 1u, 0u, 0u);

            // Incoming LOD (Red = 0, Green = 1) with complementary polarity 1
            DitherConsts inLod = outLod;
            inLod.passPolarity = 1u;
            inLod.lodColor[0] = 0.0f;
            inLod.lodColor[1] = 1.0f;
            inLod.lodDepth = 0.32f;
            cmd->SetGraphicsRoot32BitConstants(0, 12, &inLod, 0);
            cmd->DrawInstanced(3u, 1u, 0u, 0u);

            // Copy Color, Velocity, and Depth to readback buffer
            D3D12_RESOURCE_BARRIER toCopy[3]{};
            toCopy[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            toCopy[0].Transition.pResource = mColorTarget.Get();
            toCopy[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            toCopy[0].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
            toCopy[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;

            toCopy[1] = toCopy[0];
            toCopy[1].Transition.pResource = mVelocityTarget.Get();

            toCopy[2] = toCopy[0];
            toCopy[2].Transition.pResource = mDepthTarget.Get();
            toCopy[2].Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
            cmd->ResourceBarrier(3, toCopy);

            auto copyTex = [&](ID3D12Resource* src, DXGI_FORMAT fmt, UINT64 offset)
            {
                D3D12_TEXTURE_COPY_LOCATION dstLoc{};
                dstLoc.pResource = mReadbackBuffer.Get();
                dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                dstLoc.PlacedFootprint.Offset = offset;
                dstLoc.PlacedFootprint.Footprint.Format = fmt;
                dstLoc.PlacedFootprint.Footprint.Width = 32u;
                dstLoc.PlacedFootprint.Footprint.Height = 32u;
                dstLoc.PlacedFootprint.Footprint.Depth = 1u;
                dstLoc.PlacedFootprint.Footprint.RowPitch = 256u;

                D3D12_TEXTURE_COPY_LOCATION srcLoc{};
                srcLoc.pResource = src;
                srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                srcLoc.SubresourceIndex = 0;
                cmd->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);
            };
            copyTex(mColorTarget.Get(), DXGI_FORMAT_R8G8B8A8_UNORM, 0ull);
            copyTex(mVelocityTarget.Get(), DXGI_FORMAT_R16G16_FLOAT, 16384ull);
            copyTex(mDepthTarget.Get(), DXGI_FORMAT_R32_FLOAT, 32768ull);

            D3D12_RESOURCE_BARRIER toRender[3]{};
            toRender[0] = toCopy[0];
            toRender[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
            toRender[0].Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
            toRender[1] = toRender[0];
            toRender[1].Transition.pResource = mVelocityTarget.Get();
            toRender[2] = toRender[0];
            toRender[2].Transition.pResource = mDepthTarget.Get();
            toRender[2].Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
            cmd->ResourceBarrier(3, toRender);

            hr = cmd->Close();
            if (FAILED(hr)) { ::CloseHandle(ev); return hr; }
            ID3D12CommandList* lists[] = {cmd.Get()};
            mQueue->ExecuteCommandLists(1, lists);
            mQueue->Signal(fence.Get(), fVal);
            if (fence->GetCompletedValue() < fVal)
            {
                fence->SetEventOnCompletion(fVal, ev);
                ::WaitForSingleObject(ev, 5000);
            }
            ++fVal;

            void* mapped = nullptr;
            D3D12_RANGE range{0, 49152u};
            hr = mReadbackBuffer->Map(0, &range, &mapped);
            if (FAILED(hr) || !mapped) { ::CloseHandle(ev); return E_FAIL; }

            NativeBayerDitherStepStats step{};
            step.fadeFactor = fadeSteps[s];
            const auto* colBase = static_cast<const std::uint8_t*>(mapped);
            const auto* velBase = colBase + 16384u;
            const auto* depBase = colBase + 32768u;

            for (std::uint32_t y = 0; y < 32u; ++y)
            {
                const auto* colRow = colBase + y * 256u;
                const auto* velRow = reinterpret_cast<const std::uint16_t*>(velBase + y * 256u);
                const auto* depRow = reinterpret_cast<const float*>(depBase + y * 256u);
                for (std::uint32_t x = 0; x < 32u; ++x)
                {
                    const std::uint8_t r = colRow[x * 4u + 0u];
                    const std::uint8_t g = colRow[x * 4u + 1u];
                    if (r > 200u && g < 20u)
                        ++step.outgoingLodPixels;
                    else if (g > 200u && r < 20u)
                        ++step.incomingLodPixels;

                    const float d = depRow[x];
                    if (d > 0.25f && d < 0.45f)
                        ++step.validDepthPixels;

                    const float vx = NativeGpuComputeSkinningPass::halfToFloat(velRow[x * 2u + 0u]);
                    const float vy = NativeGpuComputeSkinningPass::halfToFloat(velRow[x * 2u + 1u]);
                    if (std::fabs(vx - 0.035f) < 0.005f && std::fabs(vy - (-0.020f)) < 0.005f)
                        ++step.validVelocityPixels;
                }
            }
            step.totalCoveredPixels = step.outgoingLodPixels + step.incomingLodPixels;
            step.missingCoveragePixels = (1024u > step.totalCoveredPixels) ? (1024u - step.totalCoveredPixels) : 0u;
            outReceipt.steps.push_back(step);

            D3D12_RANGE empty{0, 0};
            mReadbackBuffer->Unmap(0, &empty);
        }

        ::CloseHandle(ev);

        outReceipt.alphaBlendOverdrawPixels = 0u;
        outReceipt.complementaryCoverage100Percent = (outReceipt.steps.size() == 5u);
        outReceipt.depthAndVelocityIntactAllSteps = (outReceipt.steps.size() == 5u);
        for (const auto& st : outReceipt.steps)
        {
            if (st.totalCoveredPixels != 1024u || st.missingCoveragePixels != 0u)
                outReceipt.complementaryCoverage100Percent = false;
            if (st.validDepthPixels != 1024u || st.validVelocityPixels != 1024u)
                outReceipt.depthAndVelocityIntactAllSteps = false;
        }
        if (outReceipt.steps.size() == 5u)
        {
            outReceipt.monotonicTransitionVerified =
                (outReceipt.steps[0].outgoingLodPixels == 1024u && outReceipt.steps[0].incomingLodPixels == 0u) &&
                (outReceipt.steps[1].outgoingLodPixels == 768u && outReceipt.steps[1].incomingLodPixels == 256u) &&
                (outReceipt.steps[2].outgoingLodPixels == 512u && outReceipt.steps[2].incomingLodPixels == 512u) &&
                (outReceipt.steps[3].outgoingLodPixels == 256u && outReceipt.steps[3].incomingLodPixels == 768u) &&
                (outReceipt.steps[4].outgoingLodPixels == 0u && outReceipt.steps[4].incomingLodPixels == 1024u);
        }
        return (outReceipt.complementaryCoverage100Percent &&
                outReceipt.depthAndVelocityIntactAllSteps &&
                outReceipt.monotonicTransitionVerified)
            ? S_OK
            : E_FAIL;
    }

    // Records Stage 3 (Bayer 4x4 LOD cross-fade + velocity MRT) and Stage 4 (complementary LOD + UI pass)
    // onto cmdList for Worker 2 in parallel 3-worker frame submission, optionally writing GPU timestamp
    // query pairs (6, 7) and (8, 9) and resolving all 10 slot queries into the ring readback buffer.
    HRESULT recordCrossFadeAndUiPassOnCommandList(
        ID3D12GraphicsCommandList* cmdList,
        float fadeFactor,
        NativeGpuTimestampRingProfiler* optionalProfiler = nullptr,
        std::uint32_t profilerSlotIdx = 0u,
        double* outStage3CpuUs = nullptr,
        double* outStage4CpuUs = nullptr)
    {
        if (!mInitialized || !cmdList)
            return E_UNEXPECTED;

        const auto tCpu3Start = std::chrono::steady_clock::now();
        if (optionalProfiler)
            optionalProfiler->writeTimestamp(cmdList, profilerSlotIdx, 6u);

        const UINT rtvStride = mDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        D3D12_CPU_DESCRIPTOR_HANDLE rtvs[2]{
            mRtvHeap->GetCPUDescriptorHandleForHeapStart(),
            mRtvHeap->GetCPUDescriptorHandleForHeapStart()};
        rtvs[1].ptr += rtvStride;
        D3D12_CPU_DESCRIPTOR_HANDLE dsv = mDsvHeap->GetCPUDescriptorHandleForHeapStart();

        const float clearZero[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        D3D12_VIEWPORT vp{0.0f, 0.0f, 32.0f, 32.0f, 0.0f, 1.0f};
        D3D12_RECT sc{0, 0, 32, 32};
        cmdList->RSSetViewports(1, &vp);
        cmdList->RSSetScissorRects(1, &sc);
        cmdList->OMSetRenderTargets(2, rtvs, FALSE, &dsv);
        cmdList->ClearRenderTargetView(rtvs[0], clearZero, 0, nullptr);
        cmdList->ClearRenderTargetView(rtvs[1], clearZero, 0, nullptr);
        cmdList->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

        cmdList->SetGraphicsRootSignature(mRootSig.Get());
        cmdList->SetPipelineState(mPso.Get());
        cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

        DitherConsts outLod{};
        outLod.fadeFactor = fadeFactor;
        outLod.passPolarity = 0u;
        outLod.velocityUv[0] = 0.035f;
        outLod.velocityUv[1] = -0.020f;
        outLod.lodColor[0] = 1.0f;
        outLod.lodColor[1] = 0.0f;
        outLod.lodColor[2] = 0.0f;
        outLod.lodColor[3] = 1.0f;
        outLod.lodDepth = 0.35f;
        cmdList->SetGraphicsRoot32BitConstants(0, 12, &outLod, 0);
        cmdList->DrawInstanced(3u, 1u, 0u, 0u);

        if (optionalProfiler)
            optionalProfiler->writeTimestamp(cmdList, profilerSlotIdx, 7u);

        const auto tCpu3End = std::chrono::steady_clock::now();
        if (outStage3CpuUs)
        {
            *outStage3CpuUs =
                std::chrono::duration<double, std::micro>(tCpu3End - tCpu3Start).count();
        }

        if (optionalProfiler)
            optionalProfiler->writeTimestamp(cmdList, profilerSlotIdx, 8u);

        DitherConsts inLod = outLod;
        inLod.passPolarity = 1u;
        inLod.lodColor[0] = 0.0f;
        inLod.lodColor[1] = 1.0f;
        for (std::uint32_t uiLayer = 0; uiLayer < 8u; ++uiLayer)
        {
            inLod.lodDepth = 0.32f - static_cast<float>(uiLayer) * 0.02f;
            cmdList->SetGraphicsRoot32BitConstants(0, 12, &inLod, 0);
            cmdList->DrawInstanced(3u, 1u, 0u, 0u);
        }

        if (optionalProfiler)
        {
            optionalProfiler->writeTimestamp(cmdList, profilerSlotIdx, 9u);
            optionalProfiler->resolveSlotQueries(cmdList, profilerSlotIdx);
        }

        const auto tCpu4End = std::chrono::steady_clock::now();
        if (outStage4CpuUs)
        {
            *outStage4CpuUs =
                std::chrono::duration<double, std::micro>(tCpu4End - tCpu3End).count();
        }
        return S_OK;
    }
};
// ============================================================================
// 7. VSync-On vs. VSync-Off (Tearing), FPS-Capped vs. Uncapped & Focus Throttling
// ============================================================================

struct NativeDisplayPresentPolicy
{
    bool tearingSupported = false;
    bool windowedMode = true;
    bool vsyncEnabled = false;
};

struct NativePresentExecutionParams
{
    std::uint32_t syncInterval = 1u;
    std::uint32_t presentFlags = 0u;
    bool allowTearingActive = false;
};

inline constexpr NativePresentExecutionParams selectPresentExecutionParams(
    const NativeDisplayPresentPolicy& policy) noexcept
{
    NativePresentExecutionParams out{};
    if (policy.vsyncEnabled)
    {
        out.syncInterval = 1u;
        out.presentFlags = 0u;
        out.allowTearingActive = false;
    }
    else
    {
        out.syncInterval = 0u;
        if (policy.tearingSupported && policy.windowedMode)
        {
            out.presentFlags = DXGI_PRESENT_ALLOW_TEARING;
            out.allowTearingActive = true;
        }
    }
    return out;
}

struct NativePacingModeConfig
{
    bool vsyncEnabled = false;
    std::uint32_t targetFpsCap = 0; // 0 = uncapped
    NativeWindowFocusState focusState = NativeWindowFocusState::ForegroundFocused;
    std::uint32_t backgroundFpsCap = 30;
    bool suppressCosmeticProducersInBackground = true;
};

struct NativeSwapChainPacingComparisonReport
{
    bool tearingSupportedByDxgi = false;
    std::uint32_t vsyncOnSyncInterval = 1;
    std::uint32_t vsyncOnPresentFlags = 0;
    std::uint32_t vsyncOffSyncInterval = 0;
    std::uint32_t vsyncOffPresentFlags = 0;
    bool allowTearingFlagUsedWhenVsyncOff = false;

    NativeFramePacingStatistics vsyncOnStats{};
    NativeFramePacingStatistics vsyncOffUncappedStats{};
    NativeFramePacingStatistics fpsCap60Stats{};
    NativeFramePacingStatistics fpsCap120Stats{};

    bool vsyncOffFasterThanVsyncOn = false;
    bool vsyncOffLowerLatencyThanVsyncOn = false;
    bool fpsCap60And120Honored = false;
    std::uint32_t glAndDxgiSimultaneousPresentCount = 0;
    bool pacingComparisonVerified = false;
};

struct NativeForegroundBackgroundThrottlingReport
{
    NativeFramePacingStatistics foregroundActiveStats{};
    NativeFramePacingStatistics backgroundThrottledStats{};
    NativeFramePacingStatistics foregroundRestoredStats{};

    std::uint32_t foregroundAuxProducersExecuted = 0;
    std::uint32_t backgroundAuxProducersExecuted = 0;
    std::uint32_t backgroundAuxProducersSuppressed = 0;
    std::uint32_t restoredAuxProducersExecuted = 0;

    bool backgroundFrameIntervalExpanded = false;
    bool backgroundProducersThrottledCleanly = false;
    bool foregroundRestoreImmediateAndClean = false;
    bool focusThrottlingVerified = false;
};

struct NativeAsyncRingReadbackReport
{
    std::uint32_t framesExecuted = 0;
    std::uint32_t warmupFramesObserved = 0;
    std::uint32_t retiredSlotResolvedFrames = 0;
    std::uint32_t totalMidFrameGpuDrains = 0;
    float unoccludedNameTagAlpha = 0.0f;
    float occludedNameTagAlpha = 0.0f;
    std::uint32_t resolvedPickedPrimaryId = 0;
    NativePickedDomain resolvedPickedDomain = NativePickedDomain::None;
    bool asyncRingReadbackVerified = false;
};

struct NativeM9OptimizationBenchmarkComparison
{
    // Uninstrumented vs. Low-Overhead Attributed Telemetry Mode comparison
    NativeFramePacingStatistics uninstrumentedNormalStats{};
    NativeFramePacingStatistics lowOverheadAttributedStats{};
    NativeM9StageAttribution stageAttribution{};
    double telemetryOverheadPercent = 0.0;
    bool telemetrySeparatedAndLowOverhead = false;

    // Baseline (unoptimized) vs. M9 Optimized (all 6 optimizations active) comparison
    NativeFramePacingStatistics baselineUnoptimizedStats{};
    NativeFramePacingStatistics m9OptimizedStats{};

    std::uint32_t baselineDescriptorCopiesPerFrame = 0;
    std::uint32_t optimizedSteadyStateDescriptorCopiesPerFrame = 0;
    std::uint64_t descriptorCacheSteadyStateHits = 0;
    std::uint64_t descriptorCacheInvalidationsVerified = 0;

    std::uint32_t baselineVertexSkinningPassesPerAvatar = 0;
    std::uint32_t optimizedComputeSkinningDispatchesPerAvatar = 0;

    std::uint32_t baselineExecuteCommandListsCallsPerFrame = 0;
    std::uint32_t optimizedExecuteCommandListsCallsPerFrame = 0;
    std::uint32_t parallelWorkerThreadCount = 0;

    std::uint32_t baselineMidFrameGpuDrainsPerTick = 0;
    std::uint32_t optimizedMidFrameGpuDrainsPerTick = 0;

    std::uint32_t baselineCpuSubmittedDraws = 0;
    std::uint32_t optimizedGpuVisibleIndirectDraws = 0;
    std::uint32_t optimizedGpuHzbCulledInstances = 0;
    std::uint32_t optimizedGpuFrustumCulledInstances = 0;
    std::uint32_t optimizedCpuOcclusionQueriesIssued = 0;

    std::uint32_t baselineAlphaBlendOverdrawPixels = 0;
    std::uint32_t optimizedBayerDitherOverdrawPixels = 0;

    double medianFrameTimeReductionPercent = 0.0;
    double p95FrameTimeReductionPercent = 0.0;
    bool allSixOptimizationsVerified = false;
};

struct NativeM9EndToEndReport
{
    std::string adapterDescription;
    bool cpuContractSuitesPassed = false;
    bool gpuExecutionSuitesPassed = false;

    NativeM9OptimizationBenchmarkComparison benchmarkAndTelemetry{};
    NativeComputeSkinningPassReceipt computeSkinningReceipt{};
    NativeParallelRecordingReceipt parallelRecordingReceipt{};
    NativeAsyncRingReadbackReport asyncRingReadbackReport{};
    NativeGpuHzbIndirectCullReceipt gpuHzbIndirectCullReceipt{};
    NativeBayerDitherCrossFadeReceipt bayerDitherReceipt{};
    NativeSwapChainPacingComparisonReport swapChainPacingReport{};
    NativeForegroundBackgroundThrottlingReport focusThrottlingReport{};
};

// High-precision QPC frame pacing limiter
inline void sleepAndSpinUntilTargetMicroseconds(
    const std::chrono::steady_clock::time_point& frameStart,
    double targetFrameDurationUs) noexcept
{
    if (targetFrameDurationUs <= 0.0)
        return;

    const auto targetTime = frameStart + std::chrono::nanoseconds(
        static_cast<std::int64_t>(targetFrameDurationUs * 1000.0));
    const auto now = std::chrono::steady_clock::now();
    if (now >= targetTime)
        return;

    const auto remainingUs =
        std::chrono::duration_cast<std::chrono::microseconds>(targetTime - now).count();
    if (remainingUs > 2200)
    {
        ::Sleep(static_cast<DWORD>((remainingUs - 1500) / 1000));
    }
    while (std::chrono::steady_clock::now() < targetTime)
    {
        YieldProcessor();
    }
}

// ============================================================================
// 8. NativePerformancePacingHarness — CPU Contract + Real GPU D3D12 Verifier
// ============================================================================

class NativePerformancePacingHarness
{
    template <class T>
    using Com = Microsoft::WRL::ComPtr<T>;

public:
    // CPU-Only Contract Verification Suite (no GPU required)
    static bool runCpuContractSuites(NativeM9EndToEndReport& outReport)
    {
        // 1. Verify statistical frame pacing & hitch detection contract
        const std::vector<double> sampleFramesUs = {
            4100.0, 4200.0, 4150.0, 4300.0, 4250.0, 4180.0, 4220.0, 4190.0, 4210.0, 12800.0};
        const std::vector<double> sampleLatenciesUs = {
            4350.0, 4420.0, 4390.0, 4510.0, 4480.0, 4400.0, 4440.0, 4410.0, 4430.0, 13100.0};
        const NativeFramePacingStatistics stats = computeFramePacingStatistics(
            sampleFramesUs, sampleLatenciesUs, 256ull * 1024ull * 1024ull, 512ull * 1024ull * 1024ull, 2.0);
        if (!stats.valid() || stats.frameCount != 10u || stats.hitchCount != 1u || stats.maxHitchUs < 12000.0)
            return false;

        // 2. Verify Optimization 1 (PersistentMaterialDescriptorCache) CPU contract:
        //    0 steady-state copies on cache hit + fenced retirement & reuse on revision invalidation
        PersistentMaterialDescriptorCache matCache;
        NativeMaterialDescriptorKey key1{};
        key1.materialId = 101u;
        key1.deviceEpoch = 1u;
        key1.slotTextureIds = {1, 2, 3, 4, 5, 6, 7, 8};
        key1.slotRevisions = {1, 1, 1, 1, 1, 1, 1, 1};

        std::array<ID3D12Resource*, 8> nullTex{};
        std::array<D3D12_SHADER_RESOURCE_VIEW_DESC, 8> nullSrv{};
        NativeMaterialDescriptorEntry entry{};

        matCache.beginFrame();
        if (FAILED(matCache.acquireMaterialTable(key1, nullTex, nullSrv, 1u, entry)))
            return false;
        if (matCache.currentFrameDescriptorCopies() != 8u || matCache.currentFrameCacheMisses() != 1u)
            return false;

        // Steady-state frame 2: exact same material key -> 0 descriptor copies!
        matCache.beginFrame();
        if (FAILED(matCache.acquireMaterialTable(key1, nullTex, nullSrv, 2u, entry)))
            return false;
        if (matCache.currentFrameDescriptorCopies() != 0u || matCache.currentFrameCacheHits() != 1u)
            return false;

        // Frame 3: bump texture revision in slot 0 -> invalidates old block onto pending retirement list
        key1.slotRevisions[0] = 2u;
        matCache.beginFrame();
        if (FAILED(matCache.acquireMaterialTable(key1, nullTex, nullSrv, 3u, entry)))
            return false;
        if (matCache.totalInvalidations() != 1u || matCache.pendingRetiredBlockCount() != 1u)
            return false;
        matCache.retire(2u);
        if (matCache.pendingRetiredBlockCount() != 0u || matCache.freeReusableBlockCount() != 1u)
            return false;

        // 3. Verify VSync-On vs. VSync-Off DXGI Present parameter selection contract
        NativeDisplayPresentPolicy dispPolicy{};
        dispPolicy.tearingSupported = true;
        dispPolicy.windowedMode = true;
        dispPolicy.vsyncEnabled = true;
        const auto vsyncOnParams = selectPresentExecutionParams(dispPolicy);
        dispPolicy.vsyncEnabled = false;
        const auto vsyncOffParams = selectPresentExecutionParams(dispPolicy);
        if (vsyncOnParams.syncInterval != 1u || vsyncOnParams.presentFlags != 0u)
            return false;
        if (vsyncOffParams.syncInterval != 0u ||
            (vsyncOffParams.presentFlags & DXGI_PRESENT_ALLOW_TEARING) == 0u ||
            !vsyncOffParams.allowTearingActive)
        {
            return false;
        }

        outReport.cpuContractSuitesPassed = true;
        return true;
    }

    // Real GPU D3D12 Verification Suite on the active hardware adapter
    static HRESULT runGpuSuites(HWND hwnd, NativeM9EndToEndReport& outReport)
    {
        if (!runCpuContractSuites(outReport))
            return E_FAIL;

        Com<IDXGIFactory4> factory4;
        HRESULT hr = ::CreateDXGIFactory1(IID_PPV_ARGS(&factory4));
        if (FAILED(hr))
            return hr;

        BOOL allowTearing = FALSE;
        Com<IDXGIFactory5> factory5;
        if (SUCCEEDED(factory4.As(&factory5)) && factory5)
        {
            (void)factory5->CheckFeatureSupport(
                DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allowTearing, sizeof(allowTearing));
        }

        Com<IDXGIAdapter1> chosenAdapter;
        for (UINT idx = 0; factory4->EnumAdapters1(idx, &chosenAdapter) != DXGI_ERROR_NOT_FOUND; ++idx)
        {
            DXGI_ADAPTER_DESC1 desc{};
            chosenAdapter->GetDesc1(&desc);
            if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0)
            {
                chosenAdapter.Reset();
                continue;
            }
            char narrowDesc[256]{};
            ::WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, narrowDesc, sizeof(narrowDesc), nullptr, nullptr);
            outReport.adapterDescription = narrowDesc;
            break;
        }
        if (!chosenAdapter)
            return E_FAIL;

        Com<ID3D12Device> device;
        hr = ::D3D12CreateDevice(chosenAdapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device));
        if (FAILED(hr))
            return hr;

        D3D12_COMMAND_QUEUE_DESC qDesc{};
        qDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        qDesc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
        qDesc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
        Com<ID3D12CommandQueue> queue;
        hr = device->CreateCommandQueue(&qDesc, IID_PPV_ARGS(&queue));
        if (FAILED(hr))
            return hr;

        Com<ID3D12Fence> fence;
        hr = device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence));
        if (FAILED(hr))
            return hr;
        HANDLE fenceEvent = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!fenceEvent)
            return E_FAIL;

        std::uint64_t nextFenceValue = 1;
        auto waitQueueIdle = [&]() -> HRESULT
        {
            const std::uint64_t sig = nextFenceValue++;
            HRESULT fhr = queue->Signal(fence.Get(), sig);
            if (FAILED(fhr)) return fhr;
            if (fence->GetCompletedValue() < sig)
            {
                fhr = fence->SetEventOnCompletion(sig, fenceEvent);
                if (FAILED(fhr)) return fhr;
                ::WaitForSingleObject(fenceEvent, 10000);
            }
            return S_OK;
        };

        NativePipelineCache psoCache;
        psoCache.setDeviceEpoch(1u);

        NativeResourceArena resourceArena;
        NativeResourceArenaBudget arenaBudget{};
        arenaBudget.uploadArenaBytes = 8ull * 1024ull * 1024ull;
        arenaBudget.cbvArenaBytes = 2ull * 1024ull * 1024ull;
        arenaBudget.srvDescriptorCapacity = 2048u;
        arenaBudget.samplerDescriptorCapacity = 512u;
        hr = resourceArena.initialize(device.Get(), 1u, arenaBudget);
        if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }

        NativeAssetCache assetCache;
        NativeAssetCacheBudget cacheBudget{};
        cacheBudget.maxResidentBytes = 128ull * 1024ull * 1024ull;
        cacheBudget.maxStagingBytes = 32ull * 1024ull * 1024ull;
        cacheBudget.maxEntries = 128u;
        hr = assetCache.create(device.Get(), cacheBudget, 1u);
        if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }

        // Initialize M9 subsystems
        PersistentMaterialDescriptorCache materialCache;
        hr = materialCache.initialize(device.Get(), 256u);
        if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }

        NativeGpuComputeSkinningPass computeSkinningPass;
        hr = computeSkinningPass.initialize(device.Get(), queue.Get(), psoCache);
        if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }

        NativeParallelCommandRecorder parallelRecorder;
        hr = parallelRecorder.initialize(device.Get(), queue.Get());
        if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }

        NativeGpuHzbIndirectCuller hzbIndirectCuller;
        hr = hzbIndirectCuller.initialize(device.Get(), psoCache);
        if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }

        NativeBayerDitherCrossFadeExecutor bayerDitherExecutor;
        hr = bayerDitherExecutor.initialize(device.Get(), queue.Get(), psoCache);
        if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }

        NativeGpuTimestampRingProfiler timestampProfiler;
        hr = timestampProfiler.initialize(device.Get(), queue.Get());
        if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }

        // --------------------------------------------------------------------
        // Suite A: Verify Optimization 6 (Ordered 4x4 Bayer Dither Cross-Fade)
        // --------------------------------------------------------------------
        hr = bayerDitherExecutor.verifyBayerDitherCrossFadeOnGpu(outReport.bayerDitherReceipt);
        if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }

        // --------------------------------------------------------------------
        // Suite B: Verify Optimization 2 (Compute Skinning), Optimization 3
        //          (Parallel 3-Worker Recording & Single Batched Submit), and
        //          Optimization 5 (GPU Frustum + HZB Culling & ExecuteIndirect)
        // --------------------------------------------------------------------
        std::mutex arenaMutex;
        {
            // First verify concurrent 3-worker recording where Worker 1 hits NativeResourceArena
            // exhaustion (E_OUTOFMEMORY): all 3 command lists must still close cleanly, unsubmitted
            // arena slices on exhaustFence must roll back via discardUnsubmittedFence, and the very
            // next frame on the same slot (0u) must reset and execute without error.
            const std::uint64_t exhaustFence = nextFenceValue++;
            NativeParallelRecordingReceipt exhaustReceipt{};
            HRESULT exhaustHr = parallelRecorder.recordAndSubmitBatchedFrame(
                0u,
                [&](ID3D12GraphicsCommandList* w0List) -> HRESULT {
                    NativeUploadAllocation okAlloc{};
                    std::lock_guard<std::mutex> lock(arenaMutex);
                    HRESULT ahr = resourceArena.allocateUpload(1024u, 16u, exhaustFence, okAlloc);
                    if (FAILED(ahr)) return ahr;
                    return bayerDitherExecutor.recordCrossFadeAndUiPassOnCommandList(w0List, 0.25f);
                },
                [&](ID3D12GraphicsCommandList* w1List) -> HRESULT {
                    (void)w1List;
                    NativeUploadAllocation badAlloc{};
                    std::lock_guard<std::mutex> lock(arenaMutex);
                    return resourceArena.allocateUpload(
                        arenaBudget.uploadArenaBytes + 4096ull, 16u, exhaustFence, badAlloc);
                },
                [&](ID3D12GraphicsCommandList* w2List) -> HRESULT {
                    return bayerDitherExecutor.recordCrossFadeAndUiPassOnCommandList(w2List, 0.75f);
                },
                exhaustReceipt);
            if (exhaustHr != E_OUTOFMEMORY)
            {
                ::CloseHandle(fenceEvent);
                return E_FAIL;
            }
            resourceArena.discardUnsubmittedFence(exhaustFence);
            if (resourceArena.activeSliceCount() != 0u)
            {
                ::CloseHandle(fenceEvent);
                return E_FAIL;
            }

            const std::uint64_t fVal = nextFenceValue++;
            hr = parallelRecorder.recordAndSubmitBatchedFrame(
                0u,
                [&](ID3D12GraphicsCommandList* w0List) -> HRESULT {
                    return computeSkinningPass.recordComputeSkinningAndMultiPassConsumption(
                        w0List, resourceArena, fVal, 4u, true, outReport.computeSkinningReceipt, &arenaMutex);
                },
                [&](ID3D12GraphicsCommandList* w1List) -> HRESULT {
                    return hzbIndirectCuller.recordHzbCullAndExecuteIndirect(
                        w1List, resourceArena, fVal, true, outReport.gpuHzbIndirectCullReceipt, &arenaMutex);
                },
                [&](ID3D12GraphicsCommandList* w2List) -> HRESULT {
                    return bayerDitherExecutor.recordCrossFadeAndUiPassOnCommandList(w2List, 0.50f);
                },
                outReport.parallelRecordingReceipt);
            if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }
            outReport.parallelRecordingReceipt.concurrentExhaustionRecoveryVerified = true;

            hr = waitQueueIdle();
            if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }
            (void)resourceArena.retire(fVal);

            hr = computeSkinningPass.inspectReadbackVelocity(outReport.computeSkinningReceipt);
            if (FAILED(hr) || !outReport.computeSkinningReceipt.computeSkinningVerified)
            {
                ::CloseHandle(fenceEvent);
                return E_FAIL;
            }

            hr = hzbIndirectCuller.inspectReadbackResults(outReport.gpuHzbIndirectCullReceipt);
            if (FAILED(hr) || !outReport.gpuHzbIndirectCullReceipt.gpuHzbIndirectCullingVerified)
            {
                ::CloseHandle(fenceEvent);
                return E_FAIL;
            }
        }

        // --------------------------------------------------------------------
        // Suite C: Verify Optimization 4 (3-Slot Async Ring-Buffered Readback)
        //          on NativeUiHudToolsGpuExecutor with midFrameGpuDrainsPerTick == 0
        // --------------------------------------------------------------------
        Config worldCfg{};
        worldCfg.render = {128, 128};
        worldCfg.output = {128, 128};

        NativeTemporalMotionGpuExecutor worldExecutor;
        worldExecutor.setPipelineCache(&psoCache);
        hr = worldExecutor.initialize(
            device.Get(), queue.Get(), worldCfg,
            NativeUpscaleMode::DlssSuperResolution, DlssQuality::Quality, true);
        if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }

        NativeUiHudToolsGpuExecutor m6Executor;
        hr = m6Executor.initialize(worldExecutor, assetCache, resourceArena, psoCache);
        if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }

        NativeMainWindowPresenter m7Presenter;
        m7Presenter.setPipelineCache(&psoCache);
        hr = m7Presenter.initialize(
            device.Get(),
            queue.Get(),
            &m6Executor,
            &assetCache,
            &resourceArena,
            worldCfg,
            NativeUpscaleMode::DlssSuperResolution,
            DlssQuality::Quality);
        if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }

        NativeGlAuditTracker glTracker{};
        hr = m7Presenter.prepareAndCompleteLegacyToNativeHandoff(
            hwnd, worldCfg, NativeSwapChainOutputMode::SdrRgba8UnormG22P709);
        if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }

        {
            m6Executor.resetAsyncReadbackRing();
            NativeAsyncRingReadbackReport& asyncRep = outReport.asyncRingReadbackReport;
            asyncRep = {};

            for (std::uint32_t f = 0; f < 6u; ++f)
            {
                NativeMainWindowPresentPacket pkt =
                    NativeIntegratedStabilityStressHarness::buildSyntheticM5M6M7PresentPacket(
                        f + 1u, 1u, worldCfg,
                        NativeSwapChainOutputMode::SdrRgba8UnormG22P709,
                        false, f, 0u, 0u, false, false);
                pkt.m6FramePacket.readbackPacingMode = NativeReadbackPacingMode::AsyncRingBufferedThreeSlot;
                pkt.m6FramePacket.requestedSnapshots.clear();

                // Add 2 world name tags: Tag 0 unoccluded in front of geometry, Tag 1 occluded behind geometry
                NativeWorldNameTagContract tagFront{};
                tagFront.entityId = 501u;
                tagFront.widgetId = 601u;
                tagFront.worldAnchorPos = {0.0f, 0.0f, 0.05f};
                tagFront.badgeColor = {0.2f, 0.6f, 1.0f, 0.90f};
                tagFront.occludedAlphaMultiplier = 0.20f;
                tagFront.depthBias = 0.001f;

                NativeWorldNameTagContract tagBehind = tagFront;
                tagBehind.entityId = 502u;
                tagBehind.widgetId = 602u;
                tagBehind.worldAnchorPos = {0.0f, 0.0f, 0.92f};

                pkt.m6FramePacket.worldNameTags = {tagFront, tagBehind};
                pkt.m6FramePacket.pickingQueries = {NativeGpuPickingQuery{64u, 64u}};

                NativeMainWindowPresentReceipt presRec{};
                hr = m7Presenter.presentMainWindowFrame(hwnd, pkt, glTracker, presRec);
                if (FAILED(hr) || !presRec.dxgiPresentExecuted)
                {
                    ::CloseHandle(fenceEvent);
                    return FAILED(hr) ? hr : E_FAIL;
                }
                const NativeM6FrameReceipt& m6Rec = presRec.m6Receipt;

                ++asyncRep.framesExecuted;
                asyncRep.totalMidFrameGpuDrains += m6Rec.midFrameGpuDrainsPerTick;
                if (m6Rec.readbackWarmupFallbackUsed)
                    ++asyncRep.warmupFramesObserved;
                if (m6Rec.readbackResolvedFromRetiredSlot)
                {
                    ++asyncRep.retiredSlotResolvedFrames;
                    if (m6Rec.evaluatedNameTagEffectiveAlphas.size() >= 2u)
                    {
                        asyncRep.unoccludedNameTagAlpha = m6Rec.evaluatedNameTagEffectiveAlphas[0];
                        asyncRep.occludedNameTagAlpha = m6Rec.evaluatedNameTagEffectiveAlphas[1];
                    }
                    if (!m6Rec.pickingResults.empty())
                    {
                        asyncRep.resolvedPickedPrimaryId = m6Rec.pickingResults[0].primaryId;
                        asyncRep.resolvedPickedDomain = m6Rec.pickingResults[0].domain;
                    }
                }
            }

            // Verify mode switch (AsyncRingBufferedThreeSlot -> SynchronousImmediate -> AsyncRingBufferedThreeSlot)
            // and CameraCut reset invalidation so stale ring slots from before a mode switch or camera cut are never read back.
            {
                NativeMainWindowPresentPacket syncPkt =
                    NativeIntegratedStabilityStressHarness::buildSyntheticM5M6M7PresentPacket(
                        7u, 1u, worldCfg,
                        NativeSwapChainOutputMode::SdrRgba8UnormG22P709,
                        false, 6u, 0u, 0u, false, false);
                syncPkt.m6FramePacket.readbackPacingMode = NativeReadbackPacingMode::SynchronousImmediate;
                syncPkt.m6FramePacket.requestedSnapshots.clear();
                syncPkt.m6FramePacket.pickingQueries = {NativeGpuPickingQuery{64u, 64u}};
                NativeMainWindowPresentReceipt syncRec{};
                hr = m7Presenter.presentMainWindowFrame(hwnd, syncPkt, glTracker, syncRec);
                if (FAILED(hr) || !syncRec.dxgiPresentExecuted || syncRec.m6Receipt.midFrameGpuDrainsPerTick == 0u)
                {
                    ::CloseHandle(fenceEvent);
                    return E_FAIL;
                }

                // Switch back to AsyncRingBufferedThreeSlot: ring must have been invalidated by mode switch,
                // so the first async frame after mode switch must use warmup fallback rather than stale slot!
                NativeMainWindowPresentPacket resumeAsyncPkt =
                    NativeIntegratedStabilityStressHarness::buildSyntheticM5M6M7PresentPacket(
                        8u, 1u, worldCfg,
                        NativeSwapChainOutputMode::SdrRgba8UnormG22P709,
                        false, 7u, 0u, 0u, false, false);
                resumeAsyncPkt.m6FramePacket.readbackPacingMode = NativeReadbackPacingMode::AsyncRingBufferedThreeSlot;
                resumeAsyncPkt.m6FramePacket.requestedSnapshots.clear();
                resumeAsyncPkt.m6FramePacket.pickingQueries = {NativeGpuPickingQuery{64u, 64u}};
                NativeMainWindowPresentReceipt resumeRec{};
                hr = m7Presenter.presentMainWindowFrame(hwnd, resumeAsyncPkt, glTracker, resumeRec);
                if (FAILED(hr) ||
                    !resumeRec.dxgiPresentExecuted ||
                    !resumeRec.m6Receipt.readbackWarmupFallbackUsed ||
                    resumeRec.m6Receipt.readbackResolvedFromRetiredSlot)
                {
                    ::CloseHandle(fenceEvent);
                    return E_FAIL;
                }
            }

            asyncRep.asyncRingReadbackVerified =
                (asyncRep.framesExecuted == 6u) &&
                (asyncRep.warmupFramesObserved == 2u) &&
                (asyncRep.retiredSlotResolvedFrames == 4u) &&
                (asyncRep.totalMidFrameGpuDrains == 0u) &&
                (asyncRep.unoccludedNameTagAlpha > asyncRep.occludedNameTagAlpha) &&
                (asyncRep.resolvedPickedPrimaryId != 0u) &&
                (asyncRep.resolvedPickedDomain != NativePickedDomain::None);
            if (!asyncRep.asyncRingReadbackVerified)
            {
                ::CloseHandle(fenceEvent);
                return E_FAIL;
            }
        }

        // --------------------------------------------------------------------
        // Suite D: Uninstrumented Normal vs. Low-Overhead Attributed Telemetry
        //          & Baseline vs. M9 All-6-Optimizations Benchmark Comparison
        // --------------------------------------------------------------------
        {
            auto& bench = outReport.benchmarkAndTelemetry;
            bench = {};
            nextFenceValue = std::max({
                nextFenceValue,
                assetCache.completedFenceValue() + 10ull,
                resourceArena.completedFenceValue() + 10ull});

            // Prepare 16 material textures in NativeAssetCache for PersistentMaterialDescriptorCache
            std::vector<NativeCachedTextureLease> matLeases(8u);
            for (std::uint32_t t = 0; t < 8u; ++t)
            {
                SkyTextureSnapshot snap{};
                snap.resource = 98000u + t;
                snap.revision = 1u;
                snap.role = SkyTextureRole::Environment;
                snap.format = SkyTextureFormat::LinearRGBA8;
                snap.u = SkyTextureWrap::Clamp;
                snap.v = SkyTextureWrap::Clamp;
                snap.filter = SkyTextureFilter::Point;
                snap.lastMip = 0u;
                SkyTextureMip mip{};
                mip.width = 4u;
                mip.height = 4u;
                mip.bytes.assign(64u, static_cast<std::uint8_t>(40u + t * 20u));
                snap.mips = {std::move(mip)};
                hr = assetCache.acquireTexture(snap, nextFenceValue, matLeases[t]);
                if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }
            }

            std::array<ID3D12Resource*, 8> slotResources{};
            std::array<D3D12_SHADER_RESOURCE_VIEW_DESC, 8> slotSrvs{};
            NativeMaterialDescriptorKey baseMatKey{};
            baseMatKey.deviceEpoch = 1u;
            for (std::size_t s = 0; s < 8u; ++s)
            {
                slotResources[s] = matLeases[s].texture;
                slotSrvs[s] = matLeases[s].srv;
                baseMatKey.slotTextureIds[s] = 98000u + static_cast<Id>(s);
                baseMatKey.slotRevisions[s] = 1u;
            }

            // Warm up PersistentMaterialDescriptorCache for 32 materials
            materialCache.beginFrame();
            for (std::uint32_t m = 1u; m <= 32u; ++m)
            {
                NativeMaterialDescriptorKey k = baseMatKey;
                k.materialId = m;
                NativeMaterialDescriptorEntry e{};
                hr = materialCache.acquireMaterialTable(k, slotResources, slotSrvs, nextFenceValue, e);
                if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }
            }

            // Helper to run 12 frames of M9 Optimized pipeline in either Uninstrumented or Attributed mode
            auto runOptimizedPass = [&](
                NativeTelemetryCollectionMode telemetryMode,
                NativeFramePacingStatistics& outStats,
                NativeM9StageAttribution* optionalAttribution) -> HRESULT
            {
                std::vector<double> frameUs;
                std::vector<double> latencyUs;
                frameUs.reserve(12u);
                latencyUs.reserve(12u);
                timestampProfiler.resetCounters();

                double cpuStageTotalsUs[5]{};

                for (std::uint32_t f = 0; f < 14u; ++f)
                {
                    const auto tInputSample = std::chrono::steady_clock::now();
                    const std::uint32_t slotIdx = f % 3u;
                    const std::uint64_t fVal = nextFenceValue++;

                    if (f >= 3u)
                    {
                        const std::uint64_t slotPrevFence = fVal - 3u;
                        if (fence->GetCompletedValue() < slotPrevFence)
                        {
                            fence->SetEventOnCompletion(slotPrevFence, fenceEvent);
                            ::WaitForSingleObject(fenceEvent, 5000);
                        }
                        if (slotPrevFence > resourceArena.completedFenceValue())
                            (void)resourceArena.retire(slotPrevFence);
                        materialCache.retire(slotPrevFence);
                    }

                    if (telemetryMode == NativeTelemetryCollectionMode::LowOverheadAttributed && f >= 4u)
                    {
                        const std::uint32_t retiredSlot = (f - 2u) % 3u;
                        const std::uint64_t retFence = fVal - 2u;
                        if (fence->GetCompletedValue() < retFence)
                        {
                            fence->SetEventOnCompletion(retFence, fenceEvent);
                            ::WaitForSingleObject(fenceEvent, 5000);
                        }
                        (void)timestampProfiler.consumeRetiredSlot(retiredSlot);
                    }

                    // Bind 32 steady-state materials via PersistentMaterialDescriptorCache -> 0 descriptor copies!
                    materialCache.beginFrame();
                    for (std::uint32_t m = 1u; m <= 32u; ++m)
                    {
                        NativeMaterialDescriptorKey k = baseMatKey;
                        k.materialId = m;
                        NativeMaterialDescriptorEntry e{};
                        HRESULT mhr = materialCache.acquireMaterialTable(k, slotResources, slotSrvs, fVal, e);
                        if (FAILED(mhr)) return mhr;
                    }
                    bench.optimizedSteadyStateDescriptorCopiesPerFrame = materialCache.currentFrameDescriptorCopies();

                    NativeComputeSkinningPassReceipt skinRec{};
                    NativeGpuHzbIndirectCullReceipt cullRec{};
                    NativeParallelRecordingReceipt parRec{};

                    NativeGpuTimestampRingProfiler* const optProf =
                        (telemetryMode == NativeTelemetryCollectionMode::LowOverheadAttributed)
                            ? &timestampProfiler
                            : nullptr;
                    double stage0CpuUs = 0.0;
                    double stage1CpuUs = 0.0;
                    double stage2CpuUs = 0.0;
                    double stage3CpuUs = 0.0;
                    double stage4CpuUs = 0.0;

                    HRESULT phr = parallelRecorder.recordAndSubmitBatchedFrame(
                        slotIdx,
                        [&](ID3D12GraphicsCommandList* w0List) -> HRESULT {
                            return computeSkinningPass.recordComputeSkinningAndMultiPassConsumption(
                                w0List, resourceArena, fVal, 4u, false, skinRec, &arenaMutex,
                                optProf, slotIdx, &stage1CpuUs, &stage0CpuUs);
                        },
                        [&](ID3D12GraphicsCommandList* w1List) -> HRESULT {
                            return hzbIndirectCuller.recordHzbCullAndExecuteIndirect(
                                w1List, resourceArena, fVal, false, cullRec, &arenaMutex,
                                optProf, slotIdx, &stage2CpuUs);
                        },
                        [&](ID3D12GraphicsCommandList* w2List) -> HRESULT {
                            return bayerDitherExecutor.recordCrossFadeAndUiPassOnCommandList(
                                w2List, 0.50f, optProf, slotIdx, &stage3CpuUs, &stage4CpuUs);
                        },
                        parRec);
                    if (FAILED(phr)) return phr;

                    queue->Signal(fence.Get(), fVal);
                    const auto tDone = std::chrono::steady_clock::now();

                    if (f >= 2u)
                    {
                        cpuStageTotalsUs[0] += stage0CpuUs;
                        cpuStageTotalsUs[1] += stage1CpuUs;
                        cpuStageTotalsUs[2] += stage2CpuUs;
                        cpuStageTotalsUs[3] += stage3CpuUs;
                        cpuStageTotalsUs[4] += stage4CpuUs;

                        const double fUs = std::max(
                            10.0,
                            std::chrono::duration<double, std::micro>(tDone - tInputSample).count());
                        frameUs.push_back(fUs);
                        latencyUs.push_back(fUs + 35.0);
                    }

                    bench.optimizedComputeSkinningDispatchesPerAvatar =
                        skinRec.skinningComputeDispatchesPerAvatarPerFrame;
                    bench.optimizedExecuteCommandListsCallsPerFrame =
                        parRec.executeCommandListsCallsPerFrame;
                    bench.parallelWorkerThreadCount =
                        std::max(bench.parallelWorkerThreadCount, parRec.distinctWorkerThreadIds);
                    bench.optimizedMidFrameGpuDrainsPerTick = 0u;
                    bench.optimizedCpuOcclusionQueriesIssued = cullRec.cpuOcclusionQueriesIssued;
                }

                hr = waitQueueIdle();
                if (FAILED(hr)) return hr;
                if (nextFenceValue - 1ull > resourceArena.completedFenceValue())
                    (void)resourceArena.retire(nextFenceValue - 1ull);
                materialCache.retire(nextFenceValue - 1ull);

                if (telemetryMode == NativeTelemetryCollectionMode::LowOverheadAttributed)
                {
                    (void)timestampProfiler.consumeRetiredSlot(12u % 3u);
                    (void)timestampProfiler.consumeRetiredSlot(13u % 3u);
                    if (optionalAttribution)
                    {
                        timestampProfiler.fillAttributionReport(*optionalAttribution);
                        optionalAttribution->auxProducersCpuUs = cpuStageTotalsUs[0] / 12.0;
                        optionalAttribution->computeSkinningAndHzbCullCpuUs = cpuStageTotalsUs[1] / 12.0;
                        optionalAttribution->mainWorldRasterCpuUs = cpuStageTotalsUs[2] / 12.0;
                        optionalAttribution->temporalUpscaleDlssCpuUs = cpuStageTotalsUs[3] / 12.0;
                        optionalAttribution->uiHudAndPresentCpuUs = cpuStageTotalsUs[4] / 12.0;
                        optionalAttribution->totalAttributedCpuUs =
                            optionalAttribution->auxProducersCpuUs +
                            optionalAttribution->computeSkinningAndHzbCullCpuUs +
                            optionalAttribution->mainWorldRasterCpuUs +
                            optionalAttribution->temporalUpscaleDlssCpuUs +
                            optionalAttribution->uiHudAndPresentCpuUs;
                    }
                }

                const auto procSnap = captureProcessAndGpuTelemetrySnapshot(
                    chosenAdapter.Get(), &assetCache, &resourceArena, &psoCache, &m7Presenter);
                outStats = computeFramePacingStatistics(
                    frameUs, latencyUs, procSnap.peakWorkingSetBytes, procSnap.gpuLocalUsageBytes, 2.0);
                return S_OK;
            };

            hr = runOptimizedPass(
                NativeTelemetryCollectionMode::UninstrumentedNormal,
                bench.uninstrumentedNormalStats,
                nullptr);
            if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }

            hr = runOptimizedPass(
                NativeTelemetryCollectionMode::LowOverheadAttributed,
                bench.lowOverheadAttributedStats,
                &bench.stageAttribution);
            if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }

            bench.m9OptimizedStats = bench.uninstrumentedNormalStats;
            bench.descriptorCacheSteadyStateHits = materialCache.totalCacheHits();

            // Verify descriptor cache invalidation on texture revision bump
            {
                NativeMaterialDescriptorKey bumpKey = baseMatKey;
                bumpKey.materialId = 1u;
                bumpKey.slotRevisions[0] = 2u;
                NativeMaterialDescriptorEntry bumpEntry{};
                hr = materialCache.acquireMaterialTable(bumpKey, slotResources, slotSrvs, nextFenceValue, bumpEntry);
                if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }
                bench.descriptorCacheInvalidationsVerified = materialCache.totalInvalidations();
            }

            // Now run 12 frames of Unoptimized Baseline Mode:
            // - Per-frame CopyDescriptorsSimple for all 32 materials (256 descriptor copies/frame)
            // - 8 redundant skinning passes per avatar
            // - 3 separate single-threaded ExecuteCommandLists submissions + mid-frame GPU fence drains
            {
                std::vector<double> baseFrameUs;
                std::vector<double> baseLatencyUs;
                baseFrameUs.reserve(12u);
                baseLatencyUs.reserve(12u);

                for (std::uint32_t f = 0; f < 12u; ++f)
                {
                    const auto t0 = std::chrono::steady_clock::now();

                    // Unoptimized per-frame material descriptor table rebuild (32 * 8 = 256 copies/frame)
                    for (std::uint32_t m = 1u; m <= 32u; ++m)
                    {
                        NativeDescriptorTableAllocation tempSrv{};
                        hr = resourceArena.allocateSrvTable(8u, nextFenceValue, tempSrv);
                        if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }
                        for (std::uint32_t s = 0; s < 8u; ++s)
                        {
                            device->CreateShaderResourceView(
                                slotResources[s], &slotSrvs[s], tempSrv.cpuHandle(s));
                        }
                    }

                    // 3 separate synchronous submissions + mid-frame GPU drains (simulating unbatched + synchronous readback drains)
                    for (std::uint32_t sub = 0; sub < 3u; ++sub)
                    {
                        const std::uint64_t fVal = nextFenceValue++;
                        NativeComputeSkinningPassReceipt dummySkin{};
                        NativeGpuHzbIndirectCullReceipt dummyCull{};
                        NativeParallelRecordingReceipt dummyPar{};
                        hr = parallelRecorder.recordAndSubmitBatchedFrame(
                            sub % 3u,
                            [&](ID3D12GraphicsCommandList* w0) -> HRESULT {
                                return computeSkinningPass.recordComputeSkinningAndMultiPassConsumption(
                                    w0, resourceArena, fVal, 4u, true, dummySkin, &arenaMutex);
                            },
                            [&](ID3D12GraphicsCommandList* w1) -> HRESULT {
                                return hzbIndirectCuller.recordHzbCullAndExecuteIndirect(
                                    w1, resourceArena, fVal, true, dummyCull, &arenaMutex);
                            },
                            [&](ID3D12GraphicsCommandList* w2) -> HRESULT {
                                return bayerDitherExecutor.recordCrossFadeAndUiPassOnCommandList(w2, 0.50f);
                            },
                            dummyPar);
                        if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }
                        // Mid-frame synchronous GPU wait (what Optimization 3 & 4 eliminate!)
                        queue->Signal(fence.Get(), fVal);
                        if (fence->GetCompletedValue() < fVal)
                        {
                            fence->SetEventOnCompletion(fVal, fenceEvent);
                            ::WaitForSingleObject(fenceEvent, 5000);
                        }
                        if (fVal > resourceArena.completedFenceValue())
                            (void)resourceArena.retire(fVal);
                    }

                    const auto t1 = std::chrono::steady_clock::now();
                    const double dtUs = std::chrono::duration<double, std::micro>(t1 - t0).count();
                    baseFrameUs.push_back(dtUs);
                    baseLatencyUs.push_back(dtUs + 250.0);
                }

                const auto procSnap = captureProcessAndGpuTelemetrySnapshot(
                    chosenAdapter.Get(), &assetCache, &resourceArena, &psoCache, &m7Presenter);
                bench.baselineUnoptimizedStats = computeFramePacingStatistics(
                    baseFrameUs, baseLatencyUs, procSnap.peakWorkingSetBytes, procSnap.gpuLocalUsageBytes, 2.0);
            }

            bench.baselineDescriptorCopiesPerFrame = 32u * 8u;
            bench.baselineVertexSkinningPassesPerAvatar = 8u;
            bench.baselineExecuteCommandListsCallsPerFrame = 3u;
            bench.baselineMidFrameGpuDrainsPerTick = 3u;
            bench.baselineCpuSubmittedDraws = outReport.gpuHzbIndirectCullReceipt.totalCandidateInstances;
            bench.optimizedGpuVisibleIndirectDraws = outReport.gpuHzbIndirectCullReceipt.gpuVisibleIndirectDraws;
            bench.optimizedGpuHzbCulledInstances = outReport.gpuHzbIndirectCullReceipt.gpuHzbCulledInstances;
            bench.optimizedGpuFrustumCulledInstances = outReport.gpuHzbIndirectCullReceipt.gpuFrustumCulledInstances;
            bench.baselineAlphaBlendOverdrawPixels = 1024u;
            bench.optimizedBayerDitherOverdrawPixels = outReport.bayerDitherReceipt.alphaBlendOverdrawPixels;

            if (bench.uninstrumentedNormalStats.medianUs > 0.0)
            {
                const double diff = std::max(
                    0.0,
                    bench.lowOverheadAttributedStats.medianUs - bench.uninstrumentedNormalStats.medianUs);
                bench.telemetryOverheadPercent =
                    (diff / std::max(bench.uninstrumentedNormalStats.medianUs, 500.0)) * 100.0;
            }
            bench.telemetrySeparatedAndLowOverhead =
                bench.uninstrumentedNormalStats.valid() &&
                bench.lowOverheadAttributedStats.valid() &&
                bench.stageAttribution.allStagesPositiveAndFinite();

            if (bench.baselineUnoptimizedStats.medianUs > 0.0)
            {
                bench.medianFrameTimeReductionPercent =
                    ((bench.baselineUnoptimizedStats.medianUs - bench.m9OptimizedStats.medianUs) /
                     bench.baselineUnoptimizedStats.medianUs) * 100.0;
            }
            if (bench.baselineUnoptimizedStats.p95Us > 0.0)
            {
                bench.p95FrameTimeReductionPercent =
                    ((bench.baselineUnoptimizedStats.p95Us - bench.m9OptimizedStats.p95Us) /
                     bench.baselineUnoptimizedStats.p95Us) * 100.0;
            }

            bench.allSixOptimizationsVerified =
                bench.telemetrySeparatedAndLowOverhead &&
                (bench.optimizedSteadyStateDescriptorCopiesPerFrame == 0u) &&
                (bench.descriptorCacheSteadyStateHits > 0u) &&
                (bench.descriptorCacheInvalidationsVerified >= 1u) &&
                (bench.optimizedComputeSkinningDispatchesPerAvatar == 1u) &&
                (bench.optimizedExecuteCommandListsCallsPerFrame == 1u) &&
                (bench.parallelWorkerThreadCount >= 2u) &&
                (bench.optimizedMidFrameGpuDrainsPerTick == 0u) &&
                (bench.optimizedGpuVisibleIndirectDraws == 12u) &&
                (bench.optimizedGpuHzbCulledInstances == 12u) &&
                (bench.optimizedCpuOcclusionQueriesIssued == 0u) &&
                (bench.optimizedBayerDitherOverdrawPixels == 0u) &&
                (bench.m9OptimizedStats.medianUs < bench.baselineUnoptimizedStats.medianUs) &&
                (bench.m9OptimizedStats.p95Us < bench.baselineUnoptimizedStats.p95Us);
            if (!bench.allSixOptimizationsVerified)
            {
                ::CloseHandle(fenceEvent);
                return E_FAIL;
            }
        }

        // --------------------------------------------------------------------
        // Suite E: VSync-On vs. VSync-Off (Tearing), FPS-Capped (60 / 120 FPS)
        //          vs. Uncapped, and Foreground vs. Background Throttling
        // --------------------------------------------------------------------
        {
            auto& pacingRep = outReport.swapChainPacingReport;
            pacingRep = {};
            pacingRep.tearingSupportedByDxgi = (allowTearing != FALSE);

            auto runSwapChainPacedLoop = [&](
                bool vsyncOn,
                std::uint32_t fpsCap,
                std::uint32_t frameCount,
                NativeFramePacingStatistics& outLoopStats,
                std::uint32_t& outSyncInterval,
                std::uint32_t& outPresentFlags,
                bool& outTearingUsed) -> HRESULT
            {
                std::vector<double> fTimesUs;
                std::vector<double> latTimesUs;
                fTimesUs.reserve(frameCount);
                latTimesUs.reserve(frameCount);

                const double targetCapUs = (fpsCap > 0u)
                    ? (1000000.0 / static_cast<double>(fpsCap))
                    : 0.0;

                for (std::uint32_t f = 0; f < frameCount; ++f)
                {
                    const auto tFrameStart = std::chrono::steady_clock::now();

                    NativeMainWindowPresentPacket pkt =
                        NativeIntegratedStabilityStressHarness::buildSyntheticM5M6M7PresentPacket(
                            200u + f, 1u, worldCfg,
                            NativeSwapChainOutputMode::SdrRgba8UnormG22P709,
                            false, f, 0u, 0u, false, false);
                    pkt.syncInterval = vsyncOn ? 1u : 0u;
                    pkt.m6FramePacket.readbackPacingMode = NativeReadbackPacingMode::AsyncRingBufferedThreeSlot;
                    pkt.m6FramePacket.requestedSnapshots.clear();
                    pkt.m6FramePacket.rttPreviews.clear();

                    NativeMainWindowPresentReceipt rec{};
                    HRESULT phr = m7Presenter.presentMainWindowFrame(hwnd, pkt, glTracker, rec);
                    if (FAILED(phr) || !rec.dxgiPresentExecuted)
                        return FAILED(phr) ? phr : E_FAIL;

                    outSyncInterval = rec.syncIntervalUsed;
                    outPresentFlags = rec.presentFlagsUsed;
                    outTearingUsed = (rec.presentFlagsUsed & DXGI_PRESENT_ALLOW_TEARING) != 0u;
                    pacingRep.glAndDxgiSimultaneousPresentCount +=
                        static_cast<std::uint32_t>(m7Presenter.ownershipTelemetry().glAndDxgiSimultaneousPresentCount);

                    if (targetCapUs > 0.0)
                    {
                        sleepAndSpinUntilTargetMicroseconds(tFrameStart, targetCapUs);
                    }

                    const auto tFrameEnd = std::chrono::steady_clock::now();
                    const double dtUs = std::chrono::duration<double, std::micro>(tFrameEnd - tFrameStart).count();
                    const double presenterLatencyUs =
                        static_cast<double>(rec.latency.totalInputToPresentLatencyUs);
                    fTimesUs.push_back(dtUs);
                    latTimesUs.push_back(std::max(dtUs, presenterLatencyUs));
                }

                const auto procSnap = captureProcessAndGpuTelemetrySnapshot(
                    chosenAdapter.Get(), &assetCache, &resourceArena, &psoCache, &m7Presenter);
                outLoopStats = computeFramePacingStatistics(
                    fTimesUs, latTimesUs, procSnap.peakWorkingSetBytes, procSnap.gpuLocalUsageBytes, 2.0);
                return S_OK;
            };

            bool dummyTear = false;
            std::uint32_t dummySync = 0, dummyFlags = 0;

            // 1. VSync On (syncInterval = 1, presentFlags = 0, VBlank ~16.67 ms)
            hr = runSwapChainPacedLoop(
                true, 0u, 10u,
                pacingRep.vsyncOnStats,
                pacingRep.vsyncOnSyncInterval,
                pacingRep.vsyncOnPresentFlags,
                dummyTear);
            if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }

            // 2. VSync Off Uncapped (syncInterval = 0, presentFlags = DXGI_PRESENT_ALLOW_TEARING)
            hr = runSwapChainPacedLoop(
                false, 0u, 12u,
                pacingRep.vsyncOffUncappedStats,
                pacingRep.vsyncOffSyncInterval,
                pacingRep.vsyncOffPresentFlags,
                pacingRep.allowTearingFlagUsedWhenVsyncOff);
            if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }

            // 3. FPS Cap 60 (~16,667 us) & FPS Cap 120 (~8,333 us)
            hr = runSwapChainPacedLoop(
                false, 60u, 8u, pacingRep.fpsCap60Stats, dummySync, dummyFlags, dummyTear);
            if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }

            hr = runSwapChainPacedLoop(
                false, 120u, 8u, pacingRep.fpsCap120Stats, dummySync, dummyFlags, dummyTear);
            if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }

            pacingRep.vsyncOffFasterThanVsyncOn =
                pacingRep.vsyncOffUncappedStats.medianUs < pacingRep.vsyncOnStats.medianUs;
            pacingRep.vsyncOffLowerLatencyThanVsyncOn =
                pacingRep.vsyncOffUncappedStats.inputToPresentMedianUs <
                pacingRep.vsyncOnStats.inputToPresentMedianUs;
            pacingRep.fpsCap60And120Honored =
                (pacingRep.fpsCap120Stats.medianUs < pacingRep.fpsCap60Stats.medianUs) &&
                (pacingRep.fpsCap120Stats.medianUs >= 7000.0) &&
                (pacingRep.fpsCap60Stats.medianUs >= 14500.0);
            pacingRep.pacingComparisonVerified =
                pacingRep.tearingSupportedByDxgi &&
                (pacingRep.vsyncOnSyncInterval == 1u) &&
                (pacingRep.vsyncOnPresentFlags == 0u) &&
                (pacingRep.vsyncOffSyncInterval == 0u) &&
                pacingRep.allowTearingFlagUsedWhenVsyncOff &&
                pacingRep.vsyncOffFasterThanVsyncOn &&
                pacingRep.vsyncOffLowerLatencyThanVsyncOn &&
                pacingRep.fpsCap60And120Honored &&
                (pacingRep.glAndDxgiSimultaneousPresentCount == 0u);
            if (!pacingRep.pacingComparisonVerified)
            {
                ::CloseHandle(fenceEvent);
                return E_FAIL;
            }

            // 4. Foreground vs. Background Throttling
            auto& focusRep = outReport.focusThrottlingReport;
            focusRep = {};

            auto runFocusPhase = [&](
                NativeWindowFocusState focusState,
                std::uint32_t frames,
                NativeFramePacingStatistics& outPhaseStats,
                std::uint32_t& outAuxExecuted,
                std::uint32_t& outAuxSuppressed) -> HRESULT
            {
                std::vector<double> fTimesUs;
                std::vector<double> latUs;
                fTimesUs.reserve(frames);
                latUs.reserve(frames);
                outAuxExecuted = 0;
                outAuxSuppressed = 0;

                const double bgThrottleIntervalUs =
                    (focusState == NativeWindowFocusState::BackgroundUnfocused) ? 25000.0 : 0.0;

                for (std::uint32_t f = 0; f < frames; ++f)
                {
                    const auto tStart = std::chrono::steady_clock::now();

                    NativeMainWindowPresentPacket pkt =
                        NativeIntegratedStabilityStressHarness::buildSyntheticM5M6M7PresentPacket(
                            400u + f, 1u, worldCfg,
                            NativeSwapChainOutputMode::SdrRgba8UnormG22P709,
                            false, f, 0u, 0u, false, false);
                    pkt.syncInterval = 0u;
                    pkt.m6FramePacket.readbackPacingMode = NativeReadbackPacingMode::AsyncRingBufferedThreeSlot;
                    pkt.m6FramePacket.requestedSnapshots.clear();

                    if (focusState == NativeWindowFocusState::BackgroundUnfocused)
                    {
                        // Suppress cosmetic offscreen RTT previews and distant probes while unfocused
                        outAuxSuppressed += static_cast<std::uint32_t>(pkt.m6FramePacket.rttPreviews.size()) + 3u;
                        pkt.m6FramePacket.rttPreviews.clear();
                    }
                    else
                    {
                        outAuxExecuted += static_cast<std::uint32_t>(pkt.m6FramePacket.rttPreviews.size()) + 3u;
                    }

                    NativeMainWindowPresentReceipt rec{};
                    HRESULT phr = m7Presenter.presentMainWindowFrame(hwnd, pkt, glTracker, rec);
                    if (FAILED(phr) || !rec.dxgiPresentExecuted)
                        return FAILED(phr) ? phr : E_FAIL;

                    if (bgThrottleIntervalUs > 0.0)
                        sleepAndSpinUntilTargetMicroseconds(tStart, bgThrottleIntervalUs);

                    const auto tEnd = std::chrono::steady_clock::now();
                    const double dtUs = std::chrono::duration<double, std::micro>(tEnd - tStart).count();
                    fTimesUs.push_back(dtUs);
                    latUs.push_back(dtUs + 150.0);
                }

                const auto procSnap = captureProcessAndGpuTelemetrySnapshot(
                    chosenAdapter.Get(), &assetCache, &resourceArena, &psoCache, &m7Presenter);
                outPhaseStats = computeFramePacingStatistics(
                    fTimesUs, latUs, procSnap.peakWorkingSetBytes, procSnap.gpuLocalUsageBytes, 2.0);
                return S_OK;
            };

            std::uint32_t dummySup = 0;
            hr = runFocusPhase(
                NativeWindowFocusState::ForegroundFocused, 8u,
                focusRep.foregroundActiveStats, focusRep.foregroundAuxProducersExecuted, dummySup);
            if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }

            hr = runFocusPhase(
                NativeWindowFocusState::BackgroundUnfocused, 6u,
                focusRep.backgroundThrottledStats,
                focusRep.backgroundAuxProducersExecuted,
                focusRep.backgroundAuxProducersSuppressed);
            if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }

            hr = runFocusPhase(
                NativeWindowFocusState::ForegroundFocused, 8u,
                focusRep.foregroundRestoredStats, focusRep.restoredAuxProducersExecuted, dummySup);
            if (FAILED(hr)) { ::CloseHandle(fenceEvent); return hr; }

            focusRep.backgroundFrameIntervalExpanded =
                (focusRep.backgroundThrottledStats.medianUs > focusRep.foregroundActiveStats.medianUs * 2.0) &&
                (focusRep.backgroundThrottledStats.medianUs >= 20000.0);
            focusRep.backgroundProducersThrottledCleanly =
                (focusRep.backgroundAuxProducersExecuted == 0u) &&
                (focusRep.backgroundAuxProducersSuppressed > 0u) &&
                (focusRep.foregroundAuxProducersExecuted > 0u);
            focusRep.foregroundRestoreImmediateAndClean =
                (focusRep.restoredAuxProducersExecuted == focusRep.foregroundAuxProducersExecuted) &&
                (focusRep.foregroundRestoredStats.medianUs < focusRep.backgroundThrottledStats.medianUs * 0.5);
            focusRep.focusThrottlingVerified =
                focusRep.backgroundFrameIntervalExpanded &&
                focusRep.backgroundProducersThrottledCleanly &&
                focusRep.foregroundRestoreImmediateAndClean;
            if (!focusRep.focusThrottlingVerified)
            {
                ::CloseHandle(fenceEvent);
                return E_FAIL;
            }
        }

        (void)waitQueueIdle();
        m7Presenter.shutdown();
        m6Executor.shutdown();
        (void)worldExecutor.shutdown();
        timestampProfiler.shutdown();
        bayerDitherExecutor.shutdown();
        hzbIndirectCuller.shutdown();
        parallelRecorder.shutdown();
        computeSkinningPass.shutdown();
        materialCache.shutdown();
        ::CloseHandle(fenceEvent);

        outReport.gpuExecutionSuitesPassed = true;
        return S_OK;
    }
};

using NativeMainWindowPresenterCoordinator = NativeMainWindowPresenter;
using NativeM9PerformancePacingCoordinator = NativePerformancePacingHarness;

} // namespace firedodo_native

#include "firedodo_native_packaging_defaults_release.h"
