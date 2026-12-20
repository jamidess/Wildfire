// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_arena_indirection_internal.h
 * @brief Paket D1 (ARCH C3 + R50 CPU follow-up): static arena compaction in-place draw/cache
 *        remapping helpers and slice-keyed rigged arena-full backoff table.
 *
 * Pure C++20 header with zero LL/D3D12 dependencies so all invariants can be compiled and
 * verified standalone under MSVC /W4 /WX.
 */

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <unordered_map>

namespace firedodo_d3d12_arena_indirection
{
    // Mapping from a static slice's pre-compaction arena span to its post-compaction span.
    struct StaticSliceRemapSpan
    {
        std::int32_t oldBaseVert = 0;
        std::uint32_t oldFirstIdx = 0u;
        std::uint32_t oldIndexCount = 0u;
        std::int32_t newBaseVert = 0;
        std::uint32_t newFirstIdx = 0u;
        std::uint64_t newDxrRangeRevision = 0u;
    };

    // Remaps a cached static arena draw item's vertex/index span (supporting both single-batch
    // slices and multi-subbatch slices where ioFirstIndex >= span.oldFirstIdx).
    // Also clears shadow IB fields since compaction compacts primary indices only.
    [[nodiscard]] inline bool remapStaticDrawSpan(
        const StaticSliceRemapSpan& span,
        std::int32_t& ioBaseVertex,
        std::uint32_t& ioFirstIndex,
        std::uint32_t drawIndexCount,
        std::uint32_t& ioShadowFirstIndex,
        std::uint32_t& ioShadowIndexCount,
        std::uint64_t& ioDxrSliceRevision) noexcept
    {
        if (ioBaseVertex != span.oldBaseVert)
        {
            return false;
        }
        if (ioFirstIndex < span.oldFirstIdx)
        {
            return false;
        }
        const std::uint32_t subIdxOffset = ioFirstIndex - span.oldFirstIdx;
        if (static_cast<std::uint64_t>(subIdxOffset) + static_cast<std::uint64_t>(drawIndexCount) >
            static_cast<std::uint64_t>(span.oldIndexCount))
        {
            return false;
        }
        if (static_cast<std::uint64_t>(span.newFirstIdx) + static_cast<std::uint64_t>(subIdxOffset) >
            0xFFFFFFFFull)
        {
            return false;
        }
        ioBaseVertex = span.newBaseVert;
        ioFirstIndex = span.newFirstIdx + subIdxOffset;
        ioShadowFirstIndex = 0u;
        ioShadowIndexCount = 0u;
        ioDxrSliceRevision = span.newDxrRangeRevision;
        return true;
    }

    // Remaps a Step2bCachedReplaySlice ownership span in-place.
    [[nodiscard]] inline bool remapStaticSliceOwnership(
        const StaticSliceRemapSpan& span,
        std::int32_t& ioArenaBaseVert,
        std::uint32_t& ioArenaFirstIdx) noexcept
    {
        if (ioArenaBaseVert != span.oldBaseVert || ioArenaFirstIdx != span.oldFirstIdx)
        {
            return false;
        }
        ioArenaBaseVert = span.newBaseVert;
        ioArenaFirstIdx = span.newFirstIdx;
        return true;
    }

    // Slice-keyed backoff for non-self rigged draws dropped due to bind/skinned arena saturation.
    // Unlike LLDrawInfo*-keyed backoff (which only covers 2bAv.map), keying by riggedSliceKey also
    // stops harvestUnrenderedDrawableFaces (crwMs) temporary stack LLDrawInfo objects from
    // repeatedly running evictIdleRiggedSlicesForArenaSpace + noteRigOwnerUploadWait every frame.
    // Automatically invalidates on ANY arena compaction (arenaGen) or slice eviction (eraseEpoch).
    struct RiggedSliceArenaFullBackoffEntry
    {
        std::uint32_t retryFrame = 0u;
        std::uint64_t arenaGen = 0u;
        std::uint64_t eraseEpoch = 0u;
        std::uint64_t vboSerial = 0u;
        std::uint32_t vboEpoch = 0u;
    };

    [[nodiscard]] inline std::uint32_t computeRiggedSliceBackoffRetryFrame(
        std::uint32_t frameNum,
        std::uint64_t sliceKey) noexcept
    {
        // Stagger across 6..9 frames (matching R50 RiggedMapDropBackoffEntry cadence) so slices
        // re-probe evenly when arena space frees up.
        const std::uint32_t mix = static_cast<std::uint32_t>((sliceKey ^ (sliceKey >> 29u)) & 3u);
        return frameNum + 6u + mix;
    }

    class RiggedSliceArenaFullBackoffTable
    {
    public:
        static constexpr std::size_t kMaxEntries = 8192u;

        void syncEpochs(std::uint64_t arenaGen, std::uint64_t eraseEpoch, std::uint32_t frameNum) noexcept
        {
            if (mLastArenaGen != arenaGen || mLastEraseEpoch != eraseEpoch)
            {
                mEntries.clear();
                mLastArenaGen = arenaGen;
                mLastEraseEpoch = eraseEpoch;
                return;
            }
            if (!mEntries.empty() && ((frameNum & 63u) == 0u || mEntries.size() > kMaxEntries))
            {
                for (auto it = mEntries.begin(); it != mEntries.end();)
                {
                    if (frameNum >= it->second.retryFrame)
                    {
                        it = mEntries.erase(it);
                    }
                    else
                    {
                        ++it;
                    }
                }
                if (mEntries.size() > kMaxEntries)
                {
                    mEntries.clear();
                }
            }
        }

        [[nodiscard]] bool isActive(
            std::uint64_t sliceKey,
            std::uint32_t frameNum,
            std::uint64_t arenaGen,
            std::uint64_t eraseEpoch,
            std::uint64_t vboSerial,
            std::uint32_t vboEpoch) noexcept
        {
            syncEpochs(arenaGen, eraseEpoch, frameNum);
            if (sliceKey == 0u || mEntries.empty())
            {
                return false;
            }
            auto it = mEntries.find(sliceKey);
            if (it == mEntries.end())
            {
                return false;
            }
            const RiggedSliceArenaFullBackoffEntry& e = it->second;
            if (e.arenaGen == arenaGen &&
                e.eraseEpoch == eraseEpoch &&
                e.vboSerial == vboSerial &&
                e.vboEpoch == vboEpoch &&
                frameNum < e.retryFrame)
            {
                return true;
            }
            mEntries.erase(it);
            return false;
        }

        void record(
            std::uint64_t sliceKey,
            std::uint32_t frameNum,
            std::uint64_t arenaGen,
            std::uint64_t eraseEpoch,
            std::uint64_t vboSerial,
            std::uint32_t vboEpoch) noexcept
        {
            if (sliceKey == 0u)
            {
                return;
            }
            syncEpochs(arenaGen, eraseEpoch, frameNum);
            if (mEntries.size() >= kMaxEntries)
            {
                return;
            }
            mEntries[sliceKey] = RiggedSliceArenaFullBackoffEntry{
                computeRiggedSliceBackoffRetryFrame(frameNum, sliceKey),
                arenaGen,
                eraseEpoch,
                vboSerial,
                vboEpoch};
        }

        void erase(std::uint64_t sliceKey) noexcept
        {
            if (sliceKey != 0u && !mEntries.empty())
            {
                mEntries.erase(sliceKey);
            }
        }

        void clear() noexcept
        {
            mEntries.clear();
        }

        [[nodiscard]] std::size_t size() const noexcept
        {
            return mEntries.size();
        }

    private:
        std::unordered_map<std::uint64_t, RiggedSliceArenaFullBackoffEntry> mEntries;
        std::uint64_t mLastArenaGen = 0u;
        std::uint64_t mLastEraseEpoch = 0u;
    };

    struct ArenaIndirectionTelemetry
    {
        std::atomic<std::uint64_t> staticCompactionsRemapped{0u};
        std::atomic<std::uint64_t> retainedGroupsRemapped{0u};
        std::atomic<std::uint64_t> retainedGroupsPruned{0u};
        std::atomic<std::uint64_t> step2bEntriesRemapped{0u};
        std::atomic<std::uint64_t> step2bEntriesPruned{0u};
        std::atomic<std::uint64_t> riggedSliceBackoffRecords{0u};
        std::atomic<std::uint64_t> riggedSliceBackoffHits{0u};
        std::atomic<std::uint64_t> riggedUploadCapCrwSkips{0u};
        std::atomic<std::uint64_t> attPartialWalkSkips{0u};
    };

    inline ArenaIndirectionTelemetry sArenaIndirectionTelemetry{};

    inline void noteStaticCompactionRemap(
        std::uint64_t retainedRemapped,
        std::uint64_t retainedPruned,
        std::uint64_t step2bRemapped,
        std::uint64_t step2bPruned) noexcept
    {
        sArenaIndirectionTelemetry.staticCompactionsRemapped.fetch_add(1u, std::memory_order_relaxed);
        sArenaIndirectionTelemetry.retainedGroupsRemapped.fetch_add(retainedRemapped, std::memory_order_relaxed);
        sArenaIndirectionTelemetry.retainedGroupsPruned.fetch_add(retainedPruned, std::memory_order_relaxed);
        sArenaIndirectionTelemetry.step2bEntriesRemapped.fetch_add(step2bRemapped, std::memory_order_relaxed);
        sArenaIndirectionTelemetry.step2bEntriesPruned.fetch_add(step2bPruned, std::memory_order_relaxed);
    }

    inline void noteRiggedSliceBackoffRecord() noexcept
    {
        sArenaIndirectionTelemetry.riggedSliceBackoffRecords.fetch_add(1u, std::memory_order_relaxed);
    }

    inline void noteRiggedSliceBackoffHit() noexcept
    {
        sArenaIndirectionTelemetry.riggedSliceBackoffHits.fetch_add(1u, std::memory_order_relaxed);
    }

    inline void noteRiggedUploadCapCrwSkip() noexcept
    {
        sArenaIndirectionTelemetry.riggedUploadCapCrwSkips.fetch_add(1u, std::memory_order_relaxed);
    }

    inline void noteAttachmentPartialWalkSkip() noexcept
    {
        sArenaIndirectionTelemetry.attPartialWalkSkips.fetch_add(1u, std::memory_order_relaxed);
    }
} // namespace firedodo_d3d12_arena_indirection
