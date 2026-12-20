// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_reserved_compact_internal.h
 * @brief Round 69 (ARCH C2 / ETW club finding): Chunked in-place GPU compaction for reserved
 *        tiled rigged arenas using a single bounded <= 32 MiB transient scratch buffer instead
 *        of allocating & discarding a 763 MiB committed full-arena copy pair.
 *
 * Kill-switch: FIREDODO_D3D12_RESERVED_COMPACT_CHUNKED=0 reverts to full-buffer copy-out/copy-back.
 * Internal header (excluded from FIREDODO_VIEWER_HEADER_ABI_ID per scripts/firedodo_source_id.py).
 */
#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d12.h>
#endif

namespace firedodo_d3d12_reserved_compact
{
    inline constexpr std::uint64_t kDefaultChunkScratchBytes = 32ull * 1024ull * 1024ull;
    inline constexpr std::uint64_t kScratchAlignBytes = 65536ull;
    inline constexpr std::uint64_t kReservedTrimVbHeadroomBytes = 32ull * 1024ull * 1024ull;
    inline constexpr std::uint64_t kReservedTrimIbHeadroomBytes = 16ull * 1024ull * 1024ull;
    inline constexpr std::uint64_t kReservedTrimPosVbHeadroomBytes = 16ull * 1024ull * 1024ull;
    inline constexpr std::uint64_t kReservedHeapGranularityBytes = 16ull * 1024ull * 1024ull;

    struct ReservedCompactChunkTelemetry
    {
        std::atomic<std::uint64_t> chunkedRuns{0u};
        std::atomic<std::uint64_t> staticChunkedRuns{0u};
        std::atomic<std::uint64_t> chunkedBatchesTotal{0u};
        std::atomic<std::uint64_t> skippedUnmovedBytesTotal{0u};
        std::atomic<std::uint64_t> movedBytesTotal{0u};
        std::atomic<std::uint64_t> scratchBytesAllocatedTotal{0u};
    };

    inline ReservedCompactChunkTelemetry sReservedCompactTelemetry{};

    inline bool parseEnvBoolDefaultTrue(const char* envName) noexcept
    {
#if defined(_MSC_VER)
        char* raw = nullptr;
        std::size_t len = 0u;
        bool on = true;
        if (_dupenv_s(&raw, &len, envName) == 0 && raw != nullptr)
        {
            on = !(raw[0] == '0' && raw[1] == '\0') &&
                 _stricmp(raw, "false") != 0 &&
                 _stricmp(raw, "off") != 0;
            std::free(raw);
        }
        return on;
#else
        const char* raw = std::getenv(envName);
        if (!raw || raw[0] == '\0') return true;
        return !(raw[0] == '0' && raw[1] == '\0');
#endif
    }

    inline bool reservedCompactChunkedEnabled() noexcept
    {
        static const bool sEnabled = parseEnvBoolDefaultTrue("FIREDODO_D3D12_RESERVED_COMPACT_CHUNKED");
        return sEnabled;
    }

    inline constexpr std::uint64_t alignUpU64(std::uint64_t value, std::uint64_t align) noexcept
    {
        return (align == 0u) ? value : ((value + align - 1u) / align) * align;
    }

    struct ChunkCopyOp
    {
        std::uint64_t srcOffsetBytes = 0u;
        std::uint64_t dstOffsetBytes = 0u;
        std::uint64_t scratchOffsetBytes = 0u;
        std::uint64_t sizeBytes = 0u;
    };

    struct ChunkCopyBatch
    {
        std::size_t firstOp = 0u;
        std::size_t opCount = 0u;
        std::uint64_t batchBytes = 0u;
    };

    struct ChunkedInPlacePlan
    {
        bool valid = false;
        std::uint64_t totalLiveBytes = 0u;
        std::uint64_t skippedUnmovedBytes = 0u;
        std::uint64_t movedBytes = 0u;
        std::uint64_t maxBatchBytes = 0u;
        std::vector<ChunkCopyOp> ops;
        std::vector<ChunkCopyBatch> batches;
    };

    // Builds an overlap-safe, bounded-scratch chunked compaction plan for a monotonically sorted,
    // strictly leftward compaction span list (dstElementOffset <= srcElementOffset).
    // Stationary spans (dst == src) are skipped completely (zero DMA bandwidth).
    // Returns valid=false if any monotonicity or leftward-safety invariant is violated so the
    // caller can safely fall back to full-buffer compaction.
    template <typename SpanT>
    inline ChunkedInPlacePlan buildChunkedInPlaceCopyPlan(
        const SpanT* spans,
        std::size_t spanCount,
        std::uint64_t elementStrideBytes,
        std::uint64_t maxChunkBytes = kDefaultChunkScratchBytes) noexcept
    {
        ChunkedInPlacePlan plan{};
        if (elementStrideBytes == 0u || maxChunkBytes < elementStrideBytes)
        {
            return plan;
        }
        // Round maxChunkBytes down to an exact element multiple so splits stay element-aligned.
        const std::uint64_t maxElementsPerChunk = maxChunkBytes / elementStrideBytes;
        const std::uint64_t alignedChunkBytes = maxElementsPerChunk * elementStrideBytes;
        if (alignedChunkBytes == 0u)
        {
            return plan;
        }
        if (spanCount == 0u)
        {
            plan.valid = true;
            return plan;
        }
        if (!spans)
        {
            return plan;
        }

        // 1. Validate strict monotonic src, strict non-overlapping dst, and leftward safety:
        //    every dstEnd <= srcEnd and every dstEnd[i] <= srcStart[i+1] so writing batch i back
        //    into target never clobbers unread source spans > i.
        std::uint64_t prevSrcEnd = 0u;
        std::uint64_t prevDstEnd = 0u;
        for (std::size_t i = 0u; i < spanCount; ++i)
        {
            const std::uint64_t srcOff = static_cast<std::uint64_t>(spans[i].srcElementOffset) * elementStrideBytes;
            const std::uint64_t dstOff = static_cast<std::uint64_t>(spans[i].dstElementOffset) * elementStrideBytes;
            const std::uint64_t bytes = static_cast<std::uint64_t>(spans[i].elementCount) * elementStrideBytes;
            if (bytes == 0u)
            {
                continue;
            }
            if (srcOff < prevSrcEnd || dstOff < prevDstEnd || dstOff > srcOff)
            {
                return plan;
            }
            if (prevDstEnd > srcOff)
            {
                return plan;
            }
            prevSrcEnd = srcOff + bytes;
            prevDstEnd = dstOff + bytes;
        }

        // 2. Pack all moved spans (dst < src) into <= alignedChunkBytes batches; skip dst == src.
        try
        {
            plan.ops.reserve(spanCount);
            std::size_t curBatchStart = 0u;
            std::uint64_t curBatchBytes = 0u;

            auto flushBatch = [&]() {
                if (plan.ops.size() > curBatchStart && curBatchBytes > 0u)
                {
                    plan.batches.push_back(ChunkCopyBatch{
                        curBatchStart,
                        plan.ops.size() - curBatchStart,
                        curBatchBytes});
                    plan.maxBatchBytes = std::max(plan.maxBatchBytes, curBatchBytes);
                    curBatchStart = plan.ops.size();
                    curBatchBytes = 0u;
                }
            };

            for (std::size_t i = 0u; i < spanCount; ++i)
            {
                const std::uint64_t srcOff = static_cast<std::uint64_t>(spans[i].srcElementOffset) * elementStrideBytes;
                const std::uint64_t dstOff = static_cast<std::uint64_t>(spans[i].dstElementOffset) * elementStrideBytes;
                const std::uint64_t bytes = static_cast<std::uint64_t>(spans[i].elementCount) * elementStrideBytes;
                if (bytes == 0u)
                {
                    continue;
                }
                plan.totalLiveBytes += bytes;
                if (dstOff == srcOff)
                {
                    plan.skippedUnmovedBytes += bytes;
                    continue;
                }

                std::uint64_t rem = bytes;
                std::uint64_t cursor = 0u;
                while (rem > 0u)
                {
                    std::uint64_t avail = alignedChunkBytes - curBatchBytes;
                    if (avail < elementStrideBytes)
                    {
                        flushBatch();
                        avail = alignedChunkBytes;
                    }
                    const std::uint64_t take = std::min(rem, avail);
                    // Keep take element-aligned (guaranteed since avail and rem are multiples of elementStrideBytes).
                    plan.ops.push_back(ChunkCopyOp{
                        srcOff + cursor,
                        dstOff + cursor,
                        curBatchBytes,
                        take});
                    curBatchBytes += take;
                    plan.movedBytes += take;
                    cursor += take;
                    rem -= take;
                    if (curBatchBytes >= alignedChunkBytes)
                    {
                        flushBatch();
                    }
                }
            }
            flushBatch();
            plan.valid = true;
        }
        catch (...)
        {
            plan = {};
            return plan;
        }
        return plan;
    }

    inline std::uint64_t computeChunkScratchBytes(
        const ChunkedInPlacePlan& vbPlan,
        const ChunkedInPlacePlan& ibPlan,
        std::uint64_t maxChunkBytes = kDefaultChunkScratchBytes) noexcept
    {
        const std::uint64_t needed = std::max(vbPlan.maxBatchBytes, ibPlan.maxBatchBytes);
        if (needed == 0u)
        {
            return 0u;
        }
        return std::min(alignUpU64(needed, kScratchAlignBytes), alignUpU64(maxChunkBytes, kScratchAlignBytes));
    }

    inline std::uint64_t computeChunkScratchBytes(
        const ChunkedInPlacePlan& vbPlan,
        const ChunkedInPlacePlan& ibPlan,
        const ChunkedInPlacePlan& posPlan,
        std::uint64_t maxChunkBytes = kDefaultChunkScratchBytes) noexcept
    {
        const std::uint64_t needed = std::max(
            std::max(vbPlan.maxBatchBytes, ibPlan.maxBatchBytes),
            posPlan.maxBatchBytes);
        if (needed == 0u)
        {
            return 0u;
        }
        return std::min(alignUpU64(needed, kScratchAlignBytes), alignUpU64(maxChunkBytes, kScratchAlignBytes));
    }

    inline std::uint64_t computeReservedTrimKeepBytes(
        std::uint64_t compactedBytes,
        std::uint64_t headroomBytes,
        std::uint64_t maxCapBytes) noexcept
    {
        const std::uint64_t desired = alignUpU64(compactedBytes + headroomBytes, kReservedHeapGranularityBytes);
        return (maxCapBytes > 0u) ? std::min(desired, alignUpU64(maxCapBytes, kReservedHeapGranularityBytes)) : desired;
    }

#if defined(_WIN32)
    inline void recordChunkedInPlaceCompaction(
        ID3D12GraphicsCommandList* cmdList,
        ID3D12Resource* targetBuf,
        D3D12_RESOURCE_STATES steadyState,
        ID3D12Resource* scratchBuf,
        D3D12_RESOURCE_STATES& ioScratchState,
        const ChunkedInPlacePlan& plan,
        std::uint64_t& ioTotalCopiedBytes) noexcept
    {
        if (!cmdList || !targetBuf || plan.batches.empty())
        {
            return;
        }
        if (!scratchBuf)
        {
            return;
        }

        auto makeBarrier = [](ID3D12Resource* r, D3D12_RESOURCE_STATES bef, D3D12_RESOURCE_STATES aft) noexcept {
            D3D12_RESOURCE_BARRIER b{};
            b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b.Transition.pResource = r;
            b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            b.Transition.StateBefore = bef;
            b.Transition.StateAfter = aft;
            return b;
        };

        D3D12_RESOURCE_STATES curTargetState = steadyState;
        for (const ChunkCopyBatch& batch : plan.batches)
        {
            // Phase 1: target (COPY_SOURCE) -> scratch (COPY_DEST)
            D3D12_RESOURCE_BARRIER outBars[2] = {};
            UINT outCount = 0u;
            if (curTargetState != D3D12_RESOURCE_STATE_COPY_SOURCE)
            {
                outBars[outCount++] = makeBarrier(targetBuf, curTargetState, D3D12_RESOURCE_STATE_COPY_SOURCE);
                curTargetState = D3D12_RESOURCE_STATE_COPY_SOURCE;
            }
            if (ioScratchState != D3D12_RESOURCE_STATE_COPY_DEST)
            {
                outBars[outCount++] = makeBarrier(scratchBuf, ioScratchState, D3D12_RESOURCE_STATE_COPY_DEST);
                ioScratchState = D3D12_RESOURCE_STATE_COPY_DEST;
            }
            if (outCount > 0u)
            {
                cmdList->ResourceBarrier(outCount, outBars);
            }
            for (std::size_t i = 0u; i < batch.opCount; ++i)
            {
                const ChunkCopyOp& op = plan.ops[batch.firstOp + i];
                cmdList->CopyBufferRegion(scratchBuf, op.scratchOffsetBytes, targetBuf, op.srcOffsetBytes, op.sizeBytes);
                ioTotalCopiedBytes += op.sizeBytes;
            }

            // Phase 2: scratch (COPY_SOURCE) -> target (COPY_DEST)
            const D3D12_RESOURCE_BARRIER backBars[2] = {
                makeBarrier(targetBuf, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST),
                makeBarrier(scratchBuf, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE),
            };
            cmdList->ResourceBarrier(2u, backBars);
            curTargetState = D3D12_RESOURCE_STATE_COPY_DEST;
            ioScratchState = D3D12_RESOURCE_STATE_COPY_SOURCE;

            for (std::size_t i = 0u; i < batch.opCount; ++i)
            {
                const ChunkCopyOp& op = plan.ops[batch.firstOp + i];
                cmdList->CopyBufferRegion(targetBuf, op.dstOffsetBytes, scratchBuf, op.scratchOffsetBytes, op.sizeBytes);
                ioTotalCopiedBytes += op.sizeBytes;
            }
        }

        // Restore target back to steady state (NON_PIXEL_SHADER_RESOURCE or INDEX_BUFFER).
        if (curTargetState != steadyState)
        {
            const D3D12_RESOURCE_BARRIER restoreBar = makeBarrier(targetBuf, curTargetState, steadyState);
            cmdList->ResourceBarrier(1u, &restoreBar);
        }
    }
#endif
} // namespace firedodo_d3d12_reserved_compact
