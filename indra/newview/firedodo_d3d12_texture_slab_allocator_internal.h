// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_d3d12_cutover_internal.h"

void setD3D12PageableResidencyPriorityHigh(
    ID3D12Device* dev,
    ID3D12Pageable* pageable) noexcept;

void setD3D12PageableResidencyPriorityMaximum(
    ID3D12Device* dev,
    ID3D12Pageable* pageable) noexcept;

bool isD3D12PageablePinnedHighResidency(ID3D12Pageable* pageable) noexcept;

class D3D12TextureSlabAllocator
{
public:
    static constexpr U64 kSlabBytes = 64ull * 1024ull * 1024ull;
    static constexpr U64 kMaxSuballocBytes = 8ull * 1024ull * 1024ull;

    struct Stats
    {
        U32 slabCount = 0u;
        U32 worldSlabCount = 0u;
        U64 totalSlabBytes = 0u;
        U64 worldSlabBytes = 0u;
        U64 usedPlacedBytes = 0u;
        U64 usedWorldPlacedBytes = 0u;
        U64 uiPlacedBytes = 0u;
        U64 worldCommittedFallbackBytes = 0u;
        U64 worldBackedDxgiBytes = 0u;
        U32 livePlacedCount = 0u;
        U32 smallAlignedCount = 0u;
        // Round 41: world slab CreateHeap latency and async pre-warm telemetry.
        U32 worldSlabWarmHits = 0u;
        U32 worldSlabSyncCreates = 0u;
        double worldSlabSyncMaxMs = 0.0;
        bool hasWarmWorldSlab = false;
        // Round 46: world slab fill-utilization histogram (0-25%, 25-50%, 50-75%, 75-100%).
        U32 worldSlabFillHist[4] = {0u, 0u, 0u, 0u};
        // R93 (Gap G8): finer 12.5% octile histogram + exact slack bytes & percentage.
        U32 worldSlabFillHist8[8] = {0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u};
        U64 worldSlabSlackBytes = 0u;
        U32 worldSlabSlackPct = 0u;
        // Round 47: cumulative lossless GPU defrag moves across world slabs.
        U64 worldSlabDefragMoves = 0u;
    };

    static D3D12TextureSlabAllocator& instance() noexcept;

    bool allocateTexture2D(
        ID3D12Device* dev,
        const D3D12_RESOURCE_DESC& baseDesc,
        D3D12_RESOURCE_STATES initialState,
        ID3D12Resource*& outResource,
        U64& outAllocBytes,
        bool* outWasPlaced = nullptr,
        bool isWorldTexture = true) noexcept;

    U64 reapEmptySlabs(U32 keepWarmEmptySlabs = 1u) noexcept;
    void maintainWorldSlabPrewarm(ID3D12Device* dev, bool allowPrewarm) noexcept;
    void noteFrameSerial(U64 frameSerial) noexcept;
    void releaseAllSlabs() noexcept;
    U64 worldBackedDxgiBytesFast() const noexcept;
    Stats queryStats() noexcept;
    U32 countWorldSlabsPinnedHighResidency() noexcept;

    bool isPlacedInSparseSlab(
        const void* resKey,
        U32 maxLiveInSparseSlab = 4u,
        U32 minTotalSlabs = 3u) noexcept;

    bool isPlacedInSparseWorldSlab(
        const void* resKey,
        U64 maxUsedBytesInSparseSlab,
        U32 maxLiveInSparseSlab,
        U32 minWorldSlabs = 2u,
        U32* outSlabId = nullptr) noexcept;

    bool tryPlaceInDenserWorldSlab(
        ID3D12Device* dev,
        U32 sourceSlabId,
        const D3D12_RESOURCE_DESC& baseDesc,
        D3D12_RESOURCE_STATES initialState,
        ID3D12Resource*& outResource,
        U64& outAllocBytes) noexcept;

    // Round 47: emptiest-slab-first targeting so defrag completely drains the sparsest
    // 64 MB world slabs to 0 live resources instead of nibbling across dozens of slabs.
    U32 selectSparsestWorldSlabsForDefrag(
        U64 maxUsedBytesInSparseSlab,
        U32 maxLiveInSparseSlab,
        U32 minWorldSlabs,
        U32* outSlabIds,
        U32 maxOut) noexcept;

    void mapResourcesToTargetSlabRanks(
        const void* const* resKeys,
        U32 count,
        const U32* targetSlabIds,
        U32 targetCount,
        U32* outRanks) noexcept;

    void noteWorldSlabDefragMove() noexcept;
};

inline D3D12TextureSlabAllocator& textureSlabAllocator() noexcept
{
    return D3D12TextureSlabAllocator::instance();
}
