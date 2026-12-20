// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_tiled_impostor_atlas_internal.h
 * @brief Round 123 (Granskning 3.1 + 3.5): Reserved (Tiled) D3D12 Avatar Impostor Atlas
 *        backed by per-slice 64 MiB ID3D12Heap allocations mapped in-place via
 *        UpdateTileMappings, eliminating 200-560 ms render-thread stalls, 2x growth VRAM
 *        spikes, CopyTextureRegion full-array copies, and old-atlas fence retirement.
 */

#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>

#if defined(_WIN32)
#include <d3d12.h>
#endif

#include "firedodo_d3d12_residency_guard_internal.h"

namespace firedodo_d3d12_tiled_impostor_atlas
{
    inline constexpr std::uint64_t kTileBytes = 65536ull;
    inline constexpr std::uint64_t kGrowFailBackoffFrames = 60ull;
    inline constexpr std::uint64_t kGrowFailLogIntervalFrames = 120ull;

    struct TiledImpostorSliceLayout
    {
        std::uint32_t widthInTiles = 0u;
        std::uint32_t heightInTiles = 0u;
        std::uint32_t tilesPerSlice = 0u;
        std::uint64_t sliceHeapBytes = 0u;

        [[nodiscard]] constexpr bool valid() const noexcept
        {
            return widthInTiles > 0u && heightInTiles > 0u &&
                   tilesPerSlice == (widthInTiles * heightInTiles) &&
                   sliceHeapBytes == (static_cast<std::uint64_t>(tilesPerSlice) * kTileBytes);
        }
    };

    struct TiledImpostorAtlasTelemetry
    {
        std::atomic<std::uint32_t> tiledActive{0u};
        std::atomic<std::uint64_t> growOps{0u};
        std::atomic<std::uint64_t> growFailCount{0u};
        std::atomic<std::uint64_t> peakGrowFootprintBytes{0u};
        std::atomic<std::uint64_t> lastGrowMicros{0u};
        std::atomic<std::uint64_t> maxGrowMicros{0u};
    };

    inline TiledImpostorAtlasTelemetry sTiledImpostorAtlasTelemetry{};

    inline void recordGrowTelemetry(std::uint64_t footprintBytes, std::uint64_t growMicros) noexcept
    {
        sTiledImpostorAtlasTelemetry.growOps.fetch_add(1u, std::memory_order_relaxed);
        sTiledImpostorAtlasTelemetry.lastGrowMicros.store(growMicros, std::memory_order_relaxed);
        std::uint64_t prevPeak =
            sTiledImpostorAtlasTelemetry.peakGrowFootprintBytes.load(std::memory_order_relaxed);
        while (footprintBytes > prevPeak &&
               !sTiledImpostorAtlasTelemetry.peakGrowFootprintBytes.compare_exchange_weak(
                   prevPeak, footprintBytes, std::memory_order_relaxed))
        {
        }
        std::uint64_t prevMaxUs =
            sTiledImpostorAtlasTelemetry.maxGrowMicros.load(std::memory_order_relaxed);
        while (growMicros > prevMaxUs &&
               !sTiledImpostorAtlasTelemetry.maxGrowMicros.compare_exchange_weak(
                   prevMaxUs, growMicros, std::memory_order_relaxed))
        {
        }
    }

    // Default ON when tiledResourcesTier >= 1 unless FIREDODO_D3D12_TILED_IMPOSTOR_ATLAS=0.
    [[nodiscard]] inline bool isTiledImpostorAtlasEnvEnabled(std::uint32_t tiledResourcesTier) noexcept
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
            const DWORD envLen = GetEnvironmentVariableA(
                "FIREDODO_D3D12_TILED_IMPOSTOR_ATLAS", envBuf, static_cast<DWORD>(sizeof(envBuf)));
            if (envLen > 0u && envBuf[0] != '\0')
            {
                val = (envBuf[0] == '0' || envBuf[0] == 'f' || envBuf[0] == 'F' ||
                       envBuf[0] == 'n' || envBuf[0] == 'N')
                          ? 0
                          : 1;
            }
#else
            const char* env = std::getenv("FIREDODO_D3D12_TILED_IMPOSTOR_ATLAS");
            if (env && env[0] != '\0')
            {
                val = (env[0] == '0' || env[0] == 'f' || env[0] == 'F' ||
                       env[0] == 'n' || env[0] == 'N')
                          ? 0
                          : 1;
            }
#endif
            sCachedEnv.store(val, std::memory_order_relaxed);
        }
        return val != 0;
    }

    [[nodiscard]] constexpr std::uint64_t computeImpostorAtlasGrowthPeakBytes(
        bool isTiled,
        std::uint64_t atlasWidth,
        std::uint64_t atlasHeight,
        std::uint32_t oldSlices,
        std::uint32_t targetSlices,
        std::uint64_t scratchBytes) noexcept
    {
        const std::uint64_t bytesPerSlicePair = atlasWidth * atlasHeight * 8ull; // Albedo 4B + Normal 4B
        const std::uint64_t activeSlices = isTiled
            ? static_cast<std::uint64_t>(targetSlices)
            : (static_cast<std::uint64_t>(oldSlices) + static_cast<std::uint64_t>(targetSlices));
        return activeSlices * bytesPerSlicePair + scratchBytes;
    }

    [[nodiscard]] constexpr bool shouldBackoffImpostorAtlasGrowth(
        std::uint64_t frameSerial,
        std::uint64_t backoffUntilFrame) noexcept
    {
        return backoffUntilFrame != 0u && frameSerial < backoffUntilFrame;
    }

    [[nodiscard]] constexpr std::uint64_t clampDeferredReleaseFenceFloor(
        std::uint64_t entryFence,
        std::uint64_t submittedFrameFence) noexcept
    {
        return (entryFence < submittedFrameFence) ? submittedFrameFence : entryFence;
    }

#if defined(_WIN32)
    inline bool createReservedImpostorAtlasTexture(
        ID3D12Device* dev,
        std::uint32_t width,
        std::uint32_t height,
        std::uint32_t maxSlices,
        DXGI_FORMAT format,
        D3D12_RESOURCE_STATES initialState,
        const wchar_t* debugName,
        ID3D12Resource** outResource,
        TiledImpostorSliceLayout& outLayout) noexcept
    {
        outLayout = {};
        if (!outResource) return false;
        *outResource = nullptr;
        if (!dev || width == 0u || height == 0u || maxSlices == 0u) return false;

        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Alignment = 0u;
        desc.Width = width;
        desc.Height = height;
        desc.DepthOrArraySize = static_cast<UINT16>(maxSlices);
        desc.MipLevels = 1u;
        desc.Format = format;
        desc.SampleDesc.Count = 1u;
        desc.SampleDesc.Quality = 0u;
        desc.Layout = D3D12_TEXTURE_LAYOUT_64KB_UNDEFINED_SWIZZLE;
        desc.Flags = D3D12_RESOURCE_FLAG_NONE;

        ID3D12Resource* res = nullptr;
        const HRESULT hr = dev->CreateReservedResource(
            &desc,
            initialState,
            nullptr,
            __uuidof(ID3D12Resource),
            reinterpret_cast<void**>(&res));
        if (FAILED(hr) || !res)
        {
            if (res) res->Release();
            return false;
        }

        UINT totalTiles = 0u;
        D3D12_PACKED_MIP_INFO packedMips{};
        D3D12_TILE_SHAPE tileShape{};
        UINT numSubresourceTilings = 1u;
        D3D12_SUBRESOURCE_TILING subTiling{};
        dev->GetResourceTiling(
            res,
            &totalTiles,
            &packedMips,
            &tileShape,
            &numSubresourceTilings,
            0u,
            &subTiling);

        if (packedMips.NumPackedMips != 0u ||
            subTiling.WidthInTiles == 0u ||
            subTiling.HeightInTiles == 0u ||
            subTiling.DepthInTiles != 1u)
        {
            res->Release();
            return false;
        }

        const std::uint64_t tilesPerSlice64 =
            static_cast<std::uint64_t>(subTiling.WidthInTiles) *
            static_cast<std::uint64_t>(subTiling.HeightInTiles);
        if (tilesPerSlice64 == 0u || tilesPerSlice64 > 0xFFFFFFFFull ||
            static_cast<std::uint64_t>(totalTiles) < tilesPerSlice64 * static_cast<std::uint64_t>(maxSlices))
        {
            res->Release();
            return false;
        }

        if (debugName && debugName[0] != L'\0')
        {
            (void)res->SetName(debugName);
        }

        outLayout.widthInTiles = subTiling.WidthInTiles;
        outLayout.heightInTiles = subTiling.HeightInTiles;
        outLayout.tilesPerSlice = static_cast<std::uint32_t>(tilesPerSlice64);
        outLayout.sliceHeapBytes = tilesPerSlice64 * kTileBytes;
        *outResource = res;
        return true;
    }

    inline bool mapImpostorAtlasSliceHeap(
        ID3D12Device* dev,
        ID3D12CommandQueue* queue,
        ID3D12Resource* reservedAtlas,
        std::uint32_t sliceIndex,
        const TiledImpostorSliceLayout& layout,
        void (*pinHeapFn)(ID3D12Device*, ID3D12Pageable*) noexcept,
        const wchar_t* heapDebugName,
        ID3D12Heap** outHeap) noexcept
    {
        if (!outHeap) return false;
        *outHeap = nullptr;
        if (!dev || !queue || !reservedAtlas || !layout.valid()) return false;

        D3D12_HEAP_DESC hd{};
        hd.SizeInBytes = layout.sliceHeapBytes;
        hd.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
        hd.Properties.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
        hd.Properties.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
        hd.Properties.CreationNodeMask = 1u;
        hd.Properties.VisibleNodeMask = 1u;
        hd.Alignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;

        ID3D12Heap* heap = nullptr;
        if (!firedodo_d3d12_residency_guard::createHeapWithResidencyGuard(
                dev,
                hd,
                D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES,
                /*allowOverbudgetFallback=*/true,
                &heap) ||
            !heap)
        {
            if (heap) heap->Release();
            return false;
        }

        if (heapDebugName && heapDebugName[0] != L'\0')
        {
            (void)heap->SetName(heapDebugName);
        }
        if (pinHeapFn)
        {
            pinHeapFn(dev, heap);
        }

        D3D12_TILED_RESOURCE_COORDINATE coord{};
        coord.X = 0u;
        coord.Y = 0u;
        coord.Z = 0u;
        coord.Subresource = sliceIndex;

        D3D12_TILE_REGION_SIZE region{};
        region.NumTiles = layout.tilesPerSlice;
        region.UseBox = TRUE;
        region.Width = layout.widthInTiles;
        region.Height = static_cast<UINT16>(layout.heightInTiles);
        region.Depth = 1u;

        const D3D12_TILE_RANGE_FLAGS rangeFlag = D3D12_TILE_RANGE_FLAG_NONE;
        const UINT heapStartOffset = 0u;
        const UINT rangeTileCount = layout.tilesPerSlice;

        queue->UpdateTileMappings(
            reservedAtlas,
            1u,
            &coord,
            &region,
            heap,
            1u,
            &rangeFlag,
            &heapStartOffset,
            &rangeTileCount,
            D3D12_TILE_MAPPING_FLAG_NONE);

        *outHeap = heap;
        return true;
    }

    inline void unmapImpostorAtlasSlice(
        ID3D12CommandQueue* queue,
        ID3D12Resource* reservedAtlas,
        std::uint32_t sliceIndex,
        const TiledImpostorSliceLayout& layout) noexcept
    {
        if (!queue || !reservedAtlas || !layout.valid()) return;

        D3D12_TILED_RESOURCE_COORDINATE coord{};
        coord.X = 0u;
        coord.Y = 0u;
        coord.Z = 0u;
        coord.Subresource = sliceIndex;

        D3D12_TILE_REGION_SIZE region{};
        region.NumTiles = layout.tilesPerSlice;
        region.UseBox = TRUE;
        region.Width = layout.widthInTiles;
        region.Height = static_cast<UINT16>(layout.heightInTiles);
        region.Depth = 1u;

        const D3D12_TILE_RANGE_FLAGS nullFlag = D3D12_TILE_RANGE_FLAG_NULL;
        const UINT rangeTileCount = layout.tilesPerSlice;

        queue->UpdateTileMappings(
            reservedAtlas,
            1u,
            &coord,
            &region,
            nullptr,
            1u,
            &nullFlag,
            nullptr,
            &rangeTileCount,
            D3D12_TILE_MAPPING_FLAG_NONE);
    }
#endif
} // namespace firedodo_d3d12_tiled_impostor_atlas
