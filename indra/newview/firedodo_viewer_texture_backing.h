// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Caller-serialized, bounded immutable CPU backing. No GL or GPU ownership.
#pragma once
#include "firedodo_native_sky_texture.h"
#include "firedodo_native_texture_demand.h"
#include <array>
#include <limits>
#include <stdexcept>

namespace firedodo_native
{
struct ViewerTextureBackingTelemetry
{
    // Cumulative counters survive reset; current bytes, entries and history do not.
    std::uint64_t bytes = 0, peakBytes = 0, stored = 0, evictions = 0, invalidations = 0;
    std::uint64_t protectionRejects = 0, visibleAttempts = 0, visibleTouches = 0;
    std::uint64_t visibleDuplicates = 0, visibleBudgetDrops = 0, historyEvictions = 0;
    std::size_t entries = 0, historyEntries = 0;
};
struct ViewerTextureBackingInfo
{
    TextureBackingProvenance provenance = TextureBackingProvenance::Unknown;
    TextureBackingReject reject = TextureBackingReject::None;
    std::uint64_t revision = 0, uploadStamp = 0;
    bool visible = false, wanted = false;
};

class ViewerTextureBacking
{
public:
    static constexpr std::uint64_t maxBytes = 64ull * 1024 * 1024;
    static constexpr std::uint64_t maxTextureBytes = 8ull * 1024 * 1024;
    static constexpr std::size_t maxEntries = 256, historyCapacity = 512;
    static constexpr std::size_t maxVisibleAttemptsPerFrame = 1024, maxVisibleTouchesPerFrame = 256;
    static constexpr std::uint64_t visibleLeaseFrames = 2;
    struct Record
    {
        std::uint64_t resource = 0, epoch = 0, generation = 0, uploadStamp = 0;
        unsigned discard = 0;
        SkyTextureSnapshot snapshot;
    };
private:
    struct Lease
    {
        std::uint64_t until = 0, touchedFrame = 0;
        bool valid = false, touched = false;
    };
    struct Entry { Record record; std::uint64_t bytes = 0, lastUse = 0; Lease lease; };
    struct History
    {
        std::uint64_t resource = 0, epoch = 0, generation = 0, revision = 0, stamp = 0, serial = 0;
        TextureBackingProvenance provenance = TextureBackingProvenance::Unknown;
        TextureBackingReject reject = TextureBackingReject::None;
        Lease lease;
    };
    std::vector<Entry> mEntries;
    std::array<History, historyCapacity> mHistory{};
    std::uint64_t mLimit = 0, mClock = 0, mHistoryClock = 0, mFrame = 0;
    std::size_t mFrameAttempts = 0, mFrameTouches = 0;
    ViewerTextureBackingTelemetry mStats;
    static constexpr auto invalid = (std::numeric_limits<std::uint64_t>::max)();
    static std::size_t checkedEntries(std::uint64_t bytes, std::size_t entries)
    {
        if (bytes > maxBytes || entries > maxEntries || (!bytes != !entries))
            throw std::invalid_argument("texture backing limits");
        return entries;
    }
    const Entry* entryFor(std::uint64_t resource) const noexcept
    {
        for (const auto& entry : mEntries)
            if (resource && entry.record.resource == resource) return &entry;
        return nullptr;
    }
    const History* historyFor(std::uint64_t resource) const noexcept
    {
        for (const auto& item : mHistory) if (resource && item.resource == resource) return &item;
        return nullptr;
    }
    Lease leaseFor(std::uint64_t resource, std::uint64_t epoch, std::uint64_t generation) const noexcept
    {
        if (const auto* entry = entryFor(resource))
            return entry->record.epoch == epoch && entry->record.generation == generation ? entry->lease : Lease{};
        if (const auto* item = historyFor(resource))
            return item->epoch == epoch && item->generation == generation ? item->lease : Lease{};
        return {};
    }
    bool visible(const Lease& lease) const noexcept { return lease.valid && mFrame < lease.until; }
    void remember(std::uint64_t resource, std::uint64_t epoch, std::uint64_t generation,
        std::uint64_t revision, std::uint64_t stamp, TextureBackingProvenance provenance,
        TextureBackingReject reject, Lease lease) noexcept
    {
        if (!resource) return;
        History* target = nullptr;
        for (auto& item : mHistory) if (item.resource == resource) { target = &item; break; }
        if (!target) for (auto& item : mHistory) if (!item.resource) { target = &item; break; }
        if (!target)
        {
            for (auto& item : mHistory) if (!target || item.serial < target->serial) target = &item;
            ++mStats.historyEvictions;
        }
        else if (!target->resource) ++mStats.historyEntries;
        if (mHistoryClock == invalid)
        { for (auto& item : mHistory) item.serial = 0; mHistoryClock = 0; }
        *target = {resource, epoch, generation, revision, stamp, ++mHistoryClock, provenance, reject, lease};
    }
    void erase(Entry& entry) noexcept
    {
        if (!entry.record.resource) return;
        const auto size = entry.bytes;
        entry = {}; // Release this owner's pixels before returning its charge.
        mStats.bytes -= size; --mStats.entries;
    }
    unsigned rank(const Record& record, const Lease& lease, const TextureWantedSet* wanted) const noexcept
    {
        if (wanted && wanted->contains(record.resource, record.epoch, mFrame)) return 2;
        return visible(lease) ? 1u : 0u;
    }
public:
    explicit ViewerTextureBacking(std::uint64_t bytes = maxBytes, std::size_t entries = maxEntries)
        : mEntries(checkedEntries(bytes, entries)), mLimit(bytes) {}
    const Record* find(std::uint64_t resource) const noexcept
    { const auto* entry = entryFor(resource); return entry ? &entry->record : nullptr; }
    bool advanceFrame(std::uint64_t frame) noexcept
    {
        if (frame == invalid || frame < mFrame) return false;
        if (frame != mFrame) { mFrame = frame; mFrameAttempts = mFrameTouches = 0; }
        return true;
    }
    ViewerTextureBackingInfo info(std::uint64_t resource, std::uint64_t epoch, std::uint64_t generation,
        const TextureWantedSet* wanted = nullptr) const noexcept
    {
        ViewerTextureBackingInfo out;
        out.wanted = wanted && wanted->contains(resource, epoch, mFrame);
        if (const auto* entry = entryFor(resource))
        {
            if (entry->record.epoch != epoch || entry->record.generation != generation)
            { out.provenance = TextureBackingProvenance::Mismatch; return out; }
            out.provenance = TextureBackingProvenance::Retained;
            out.revision = entry->record.snapshot.revision; out.uploadStamp = entry->record.uploadStamp;
            out.visible = visible(entry->lease); return out;
        }
        if (const auto* item = historyFor(resource))
        {
            if (item->epoch != epoch || item->generation != generation)
            { out.provenance = TextureBackingProvenance::Mismatch; return out; }
            out.provenance = item->provenance; out.reject = item->reject;
            out.revision = item->revision; out.uploadStamp = item->stamp; out.visible = visible(item->lease);
        }
        return out;
    }
    void invalidate(std::uint64_t resource, std::uint64_t epoch = 0, std::uint64_t generation = 0,
        std::uint64_t stamp = 0, bool keepVisible = true) noexcept
    {
        std::uint64_t revision = 0;
        Lease lease;
        if (const auto* item = historyFor(resource))
        {
            if (!epoch) epoch = item->epoch;
            if (!generation) generation = item->generation;
            revision = item->revision;
            if (!stamp) stamp = item->stamp;
            if (item->epoch == epoch && item->generation == generation) lease = item->lease;
        }
        for (auto& entry : mEntries)
            if (resource && entry.record.resource == resource)
            {
                if (!epoch) epoch = entry.record.epoch;
                if (!generation) generation = entry.record.generation;
                revision = entry.record.snapshot.revision;
                if (!stamp) stamp = entry.record.uploadStamp;
                if (entry.record.epoch == epoch && entry.record.generation == generation) lease = entry.lease;
                erase(entry); ++mStats.invalidations; break;
            }
        remember(resource, epoch, generation, revision, stamp, TextureBackingProvenance::Invalidated,
            TextureBackingReject::None, keepVisible ? lease : Lease{});
    }
    void clear() noexcept
    {
        for (auto& entry : mEntries) erase(entry);
        mHistory = {}; mStats.historyEntries = 0;
        mClock = mHistoryClock = mFrame = 0; mFrameAttempts = mFrameTouches = 0;
    }
    void touch(std::uint64_t resource) noexcept
    {
        if (mClock == invalid)
        { for (auto& entry : mEntries) entry.lastUse = 0; mClock = 0; }
        for (auto& entry : mEntries)
            if (entry.record.resource == resource) { entry.lastUse = ++mClock; return; }
    }
    bool touchVisible(std::uint64_t resource, std::uint64_t epoch, std::uint64_t generation,
        std::uint64_t frame) noexcept
    {
        if (!resource || resource == invalid || frame >= invalid - 1 || !advanceFrame(frame)) return false;
        ++mStats.visibleAttempts;
        if (mFrameAttempts == maxVisibleAttemptsPerFrame)
        { ++mStats.visibleBudgetDrops; return false; }
        ++mFrameAttempts;
        for (auto& entry : mEntries)
            if (entry.record.resource == resource && entry.record.epoch == epoch && entry.record.generation == generation)
            {
                if (entry.lease.touched && entry.lease.touchedFrame == frame)
                { ++mStats.visibleDuplicates; return true; }
                if (mFrameTouches == maxVisibleTouchesPerFrame)
                { ++mStats.visibleBudgetDrops; return false; }
                ++mFrameTouches; ++mStats.visibleTouches;
                entry.lease = {frame + visibleLeaseFrames, frame, true, true};
                touch(resource);
                remember(resource, epoch, generation, entry.record.snapshot.revision, entry.record.uploadStamp,
                    TextureBackingProvenance::Retained, TextureBackingReject::None, entry.lease);
                return true;
            }
        return false; // No missing-resource metadata or pixel entry is allocated.
    }
    bool retain(Record record, const TextureWantedSet* wanted = nullptr) noexcept
    {
        const auto lease = leaseFor(record.resource, record.epoch, record.generation);
        // A newer accepted version always invalidates the old bytes, even on rejection.
        invalidate(record.resource, record.epoch, record.generation, record.uploadStamp);
        const auto reject = [&](TextureBackingReject why) {
            remember(record.resource, record.epoch, record.generation, record.snapshot.revision, record.uploadStamp,
                TextureBackingProvenance::Rejected, why, lease);
            if (why == TextureBackingReject::ProtectedCapacity) ++mStats.protectionRejects;
            return false;
        };
        if (!record.resource || !record.epoch || !record.generation ||
            record.snapshot.resource != record.resource || !record.snapshot.revision || record.discard > 31)
            return reject(TextureBackingReject::InvalidSnapshot);
        if (record.snapshot.format != SkyTextureFormat::LinearRGBA8)
            return reject(TextureBackingReject::UnsupportedFormat);
        if (record.snapshot.mips.size() != 1 || record.snapshot.lastMip != 0u)
            return reject(TextureBackingReject::UnsupportedLayout);
        if (record.snapshot.validate() != SkyTextureCheck::Ready || !record.snapshot.mips[0].bytes.isShared())
            return reject(TextureBackingReject::InvalidSnapshot);
        if (!mLimit || mEntries.empty()) return reject(TextureBackingReject::Disabled);
        const auto size = static_cast<std::uint64_t>(record.snapshot.mips[0].bytes.size());
        if (size > maxTextureBytes || size > mLimit) return reject(TextureBackingReject::Oversize);
        const auto incoming = rank(record, lease, wanted);
        const auto eligible = [&](const Entry& entry) {
            const auto priority = rank(entry.record, entry.lease, wanted);
            return incoming == 0 ? priority == 0 : priority < incoming;
        };
        std::uint64_t reclaimable = mLimit - mStats.bytes;
        bool slot = false;
        for (const auto& entry : mEntries)
        {
            if (!entry.record.resource) slot = true;
            else if (eligible(entry)) { reclaimable += entry.bytes; slot = true; }
        }
        // Rejection leaves every other record intact; no partial eviction prefix.
        if (!slot || reclaimable < size) return reject(TextureBackingReject::ProtectedCapacity);
        Entry* target = nullptr;
        for (;;)
        {
            for (auto& entry : mEntries) if (!entry.record.resource) { target = &entry; break; }
            if (target && size <= mLimit - mStats.bytes) break;
            Entry* oldest = nullptr;
            for (auto& entry : mEntries)
                if (entry.record.resource && eligible(entry) && (!oldest ||
                    rank(entry.record, entry.lease, wanted) < rank(oldest->record, oldest->lease, wanted) ||
                    (rank(entry.record, entry.lease, wanted) == rank(oldest->record, oldest->lease, wanted) && entry.lastUse < oldest->lastUse))) oldest = &entry;
            if (!oldest) return reject(TextureBackingReject::ProtectedCapacity);
            remember(oldest->record.resource, oldest->record.epoch, oldest->record.generation,
                oldest->record.snapshot.revision, oldest->record.uploadStamp, TextureBackingProvenance::Evicted,
                TextureBackingReject::None, oldest->lease);
            erase(*oldest); ++mStats.evictions;
        }
        target->record = std::move(record); target->bytes = size; target->lease = lease;
        ++mStats.entries; mStats.bytes += size;
        if (mStats.bytes > mStats.peakBytes) mStats.peakBytes = mStats.bytes;
        touch(target->record.resource);
        remember(target->record.resource, target->record.epoch, target->record.generation,
            target->record.snapshot.revision, target->record.uploadStamp, TextureBackingProvenance::Retained,
            TextureBackingReject::None, target->lease);
        ++mStats.stored;
        return true;
    }
    ViewerTextureBackingTelemetry telemetry() const noexcept { return mStats; }
};
}
