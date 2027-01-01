// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_dxr_arena_moves_internal.h
 * @brief Where each live slice went when the static arena was repacked, for the ray tracing caches.
 *
 * A repack copies every live slice unchanged to a new place and gives it a new revision. A BLAS and
 * its opacity micromap hold their own copy of the triangles, so those built from the old place are
 * still right: only their cache keys have to move. Before this, a repack freed every static BLAS and
 * they were built again at 16-48 per frame. In the log of 2026-12-24 the traced world fell from 6043
 * parts to 216 at one repack and was still refilling 14 s later, a pulse in all shadows and light.
 */
#pragma once

#include "firedodo_dxr_static_arena_policy.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace firedodo_dxr_static
{
struct ArenaMove
{
    std::int32_t oldBaseVertex = 0;
    std::uint32_t oldFirstIndex = 0u;
    std::uint32_t indexCount = 0u; // of the whole slice
    std::int32_t newBaseVertex = 0;
    std::uint32_t newFirstIndex = 0u;
    std::uint64_t newRevision = 0u;
};

class ArenaMoves
{
public:
    ArenaMoves(std::uint64_t oldGeneration, std::uint64_t newGeneration, std::size_t sliceCount)
        : mOldGeneration(oldGeneration), mNewGeneration(newGeneration)
    {
        mByOldRevision.reserve(sliceCount);
    }

    // A slice that is not added is only built again.
    void add(std::uint64_t oldRevision, const ArenaMove& move) noexcept
    {
        if (oldRevision == 0u || move.newRevision == 0u)
        {
            return;
        }
        try
        {
            mByOldRevision.emplace(oldRevision, move);
        }
        catch (...)
        {
        }
    }

    std::uint64_t oldGeneration() const noexcept { return mOldGeneration; }
    std::uint64_t newGeneration() const noexcept { return mNewGeneration; }
    std::size_t size() const noexcept { return mByOldRevision.size(); }

    // Moves a range or a cache key (firstIndex, indexCount, baseVertex, contentRevision). A draw can
    // cover a part of its slice, so its offset into the slice is kept. A range of a slice that was
    // not live, or one that has moved already, is left as it is.
    template <class Range>
    bool move(Range& range) const noexcept
    {
        const auto found = mByOldRevision.find(range.contentRevision);
        if (found == mByOldRevision.end())
        {
            return false;
        }
        const ArenaMove& slice = found->second;
        if (range.baseVertex != slice.oldBaseVertex || range.firstIndex < slice.oldFirstIndex)
        {
            return false;
        }
        const std::uint32_t offset = range.firstIndex - slice.oldFirstIndex;
        if (static_cast<std::uint64_t>(offset) + range.indexCount > slice.indexCount)
        {
            return false;
        }
        range.baseVertex = slice.newBaseVertex;
        range.firstIndex = slice.newFirstIndex + offset;
        range.contentRevision = slice.newRevision;
        return true;
    }

private:
    std::uint64_t mOldGeneration = 0u;
    std::uint64_t mNewGeneration = 0u;
    std::unordered_map<std::uint64_t, ArenaMove> mByOldRevision;
};

// The latest repack. The harvest publishes it; the render thread reads it.
class ArenaMoveJournal
{
public:
    void publish(std::shared_ptr<const ArenaMoves> moves) noexcept
    {
        const std::lock_guard<std::mutex> lock(mMutex);
        mLatest.swap(moves);
    }

    // The moves that led to this arena generation, or null after a reset or another repack.
    std::shared_ptr<const ArenaMoves> into(std::uint64_t generation) const noexcept
    {
        const std::lock_guard<std::mutex> lock(mMutex);
        return (mLatest && mLatest->newGeneration() == generation) ? mLatest : nullptr;
    }

private:
    mutable std::mutex mMutex;
    std::shared_ptr<const ArenaMoves> mLatest;
};

inline ArenaMoveJournal& arenaMoveJournal() noexcept
{
    static ArenaMoveJournal journal;
    return journal;
}
} // namespace firedodo_dxr_static
