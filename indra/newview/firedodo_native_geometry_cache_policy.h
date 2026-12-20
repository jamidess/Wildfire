// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Portable, single-threaded geometry-cache admission metadata.
// This policy proves neither GPU completion nor resource ownership. The wrapper
// must drain every COPY/consumer version before calling releaseRetired().
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace firedodo_native
{
inline constexpr auto geometryCacheInvalid = (std::numeric_limits<std::uint64_t>::max)();

enum class GeometryCachePolicyCheck
{
    Ready, AlreadyRegistered, InvalidArgument, NotCreated, AlreadyCreated,
    OwnerMismatch, StaleEpoch, StaleHandle, Removed, NotRegistered,
    SlotsFull, Protected, CpuBudgetExhausted, CpuSnapshotsFull, Overflow
};

inline const char* geometryCachePolicyCheckName(GeometryCachePolicyCheck value) noexcept
{
    switch (value)
    {
#define FIREDODO_GEOMETRY_POLICY_NAME(x) case GeometryCachePolicyCheck::x: return #x
        FIREDODO_GEOMETRY_POLICY_NAME(Ready); FIREDODO_GEOMETRY_POLICY_NAME(AlreadyRegistered);
        FIREDODO_GEOMETRY_POLICY_NAME(InvalidArgument); FIREDODO_GEOMETRY_POLICY_NAME(NotCreated);
        FIREDODO_GEOMETRY_POLICY_NAME(AlreadyCreated); FIREDODO_GEOMETRY_POLICY_NAME(OwnerMismatch);
        FIREDODO_GEOMETRY_POLICY_NAME(StaleEpoch); FIREDODO_GEOMETRY_POLICY_NAME(StaleHandle);
        FIREDODO_GEOMETRY_POLICY_NAME(Removed); FIREDODO_GEOMETRY_POLICY_NAME(NotRegistered);
        FIREDODO_GEOMETRY_POLICY_NAME(SlotsFull); FIREDODO_GEOMETRY_POLICY_NAME(Protected);
        FIREDODO_GEOMETRY_POLICY_NAME(CpuBudgetExhausted); FIREDODO_GEOMETRY_POLICY_NAME(CpuSnapshotsFull);
        FIREDODO_GEOMETRY_POLICY_NAME(Overflow);
#undef FIREDODO_GEOMETRY_POLICY_NAME
    }
    return "InvalidArgument";
}

struct GeometryCacheHandle
{
    std::uint64_t owner = 0, deviceEpoch = 0;
    std::uint32_t slot = (std::numeric_limits<std::uint32_t>::max)();
    std::uint64_t generation = 0;
    bool valid() const noexcept
    {
        return owner && owner != geometryCacheInvalid && deviceEpoch && deviceEpoch != geometryCacheInvalid &&
            slot != (std::numeric_limits<std::uint32_t>::max)() && generation && generation != geometryCacheInvalid;
    }
    bool operator==(const GeometryCacheHandle& other) const noexcept
    { return owner == other.owner && deviceEpoch == other.deviceEpoch && slot == other.slot && generation == other.generation; }
    bool operator!=(const GeometryCacheHandle& other) const noexcept { return !(*this == other); }
};

struct GeometryCpuReservation
{
    std::uint64_t owner = 0, deviceEpoch = 0, serial = 0;
    GeometryCacheHandle handle{};
    std::uint64_t bytes = 0;
    bool valid() const noexcept
    {
        return handle.valid() && owner == handle.owner && deviceEpoch == handle.deviceEpoch &&
            serial && serial != geometryCacheInvalid && bytes && bytes != geometryCacheInvalid;
    }
    bool operator==(const GeometryCpuReservation& other) const noexcept
    { return owner == other.owner && deviceEpoch == other.deviceEpoch && serial == other.serial && handle == other.handle && bytes == other.bytes; }
};

struct GeometryPhysicalUpload
{
    std::uint64_t resource = 0, revision = 0;
    bool valid() const noexcept
    { return resource && resource != geometryCacheInvalid && revision && revision != geometryCacheInvalid; }
};

struct GeometryCachePolicyLimits
{
    std::size_t maxEntries = 16;
    std::size_t maxCpuSnapshots = 49;
    std::uint64_t maxCpuBytes = 64ull * 1024 * 1024;
};

enum class GeometryCacheSlotState { Invalid, Free, Live, Retiring, Exhausted };
struct GeometryCacheSlotInfo
{
    GeometryCacheSlotState state = GeometryCacheSlotState::Invalid;
    GeometryCacheHandle handle{};
    std::uint64_t resource = 0, generation = 0, physicalRevision = 0, cpuBytes = 0;
    std::size_t cpuSnapshots = 0;
};
struct GeometryCachePolicyStats
{
    std::size_t liveSlots = 0, retiringSlots = 0, freeSlots = 0, exhaustedSlots = 0;
    std::size_t cpuSnapshots = 0;
    std::uint64_t cpuBytes = 0, peakCpuBytes = 0, physicalUploadsIssued = 0;
};

class GeometryCachePolicy
{
public:
    static constexpr std::size_t maxEntries = 32, maxCpuSnapshots = 128;

private:
    struct Slot
    {
        GeometryCacheSlotState state = GeometryCacheSlotState::Free;
        std::uint64_t resource = 0, generation = 0, physicalRevision = 0, cpuBytes = 0;
        std::size_t cpuSnapshots = 0;
    };
    struct Reservation { GeometryCpuReservation value{}; bool active = false; };
    std::array<Slot, maxEntries> mSlots{};
    std::array<Reservation, maxCpuSnapshots> mReservations{};
    GeometryCachePolicyLimits mLimits{};
    std::uint64_t mOwner = 0, mEpoch = 0, mLastReservation = 0;
    std::uint64_t mCpuBytes = 0, mPeakCpuBytes = 0, mPhysicalUploadsIssued = 0;
    std::size_t mCpuSnapshots = 0;

#if defined(FIREDODO_GEOMETRY_CACHE_POLICY_TEST_HOOKS)
    friend struct GeometryCachePolicyTestAccess;
#endif

    static bool canAdvance(std::uint64_t value) noexcept { return value < geometryCacheInvalid - 1; }
    GeometryCacheHandle handle(std::size_t index) const noexcept
    { return {mOwner, mEpoch, static_cast<std::uint32_t>(index), mSlots[index].generation}; }
    GeometryCachePolicyCheck current(GeometryCacheHandle value) const noexcept
    {
        if (!created()) return GeometryCachePolicyCheck::NotCreated;
        if (!value.valid() || value.slot >= mLimits.maxEntries) return GeometryCachePolicyCheck::InvalidArgument;
        if (value.owner != mOwner) return GeometryCachePolicyCheck::OwnerMismatch;
        if (value.deviceEpoch != mEpoch) return GeometryCachePolicyCheck::StaleEpoch;
        if (value.generation != mSlots[value.slot].generation) return GeometryCachePolicyCheck::StaleHandle;
        return GeometryCachePolicyCheck::Ready;
    }
    Reservation* reservation(GeometryCpuReservation value) noexcept
    {
        if (!value.valid() || value.owner != mOwner || value.deviceEpoch != mEpoch) return nullptr;
        for (auto& entry : mReservations)
            if (entry.active && entry.value == value) return &entry;
        return nullptr;
    }

public:
    GeometryCachePolicy() = default;
    GeometryCachePolicy(const GeometryCachePolicy&) = delete;
    GeometryCachePolicy& operator=(const GeometryCachePolicy&) = delete;
    GeometryCachePolicy(GeometryCachePolicy&&) = delete;
    GeometryCachePolicy& operator=(GeometryCachePolicy&&) = delete;
    bool created() const noexcept { return mOwner != 0; }
    const GeometryCachePolicyLimits& limits() const noexcept { return mLimits; }
    // The wrapper supplies a unique owner for this policy's entire lifetime;
    // this portable metadata class does not register physical fence identities.
    GeometryCachePolicyCheck create(std::uint64_t owner, std::uint64_t deviceEpoch,
        const GeometryCachePolicyLimits& limits = {}) noexcept
    {
        if (created()) return GeometryCachePolicyCheck::AlreadyCreated;
        if (!owner || owner == geometryCacheInvalid || !deviceEpoch || deviceEpoch == geometryCacheInvalid ||
            !limits.maxEntries || limits.maxEntries > maxEntries || !limits.maxCpuSnapshots ||
            limits.maxCpuSnapshots > maxCpuSnapshots || !limits.maxCpuBytes || limits.maxCpuBytes == geometryCacheInvalid)
            return GeometryCachePolicyCheck::InvalidArgument;
        mOwner = owner; mEpoch = deviceEpoch; mLimits = limits;
        return GeometryCachePolicyCheck::Ready;
    }
    GeometryCachePolicyCheck validate(GeometryCacheHandle value) const noexcept
    {
        const auto check = current(value);
        if (check != GeometryCachePolicyCheck::Ready) return check;
        return mSlots[value.slot].state == GeometryCacheSlotState::Live ?
            GeometryCachePolicyCheck::Ready : GeometryCachePolicyCheck::Removed;
    }
    GeometryCachePolicyCheck resource(GeometryCacheHandle value, std::uint64_t& output) const noexcept
    {
        output = 0; const auto check = validate(value);
        if (check == GeometryCachePolicyCheck::Ready) output = mSlots[value.slot].resource;
        return check;
    }
    std::uint64_t resource(GeometryCacheHandle value) const noexcept
    { std::uint64_t output = 0; (void)resource(value, output); return output; }
    bool isRetiring(GeometryCacheHandle value) const noexcept
    { return current(value) == GeometryCachePolicyCheck::Ready && mSlots[value.slot].state == GeometryCacheSlotState::Retiring; }

    GeometryCachePolicyCheck lookupResource(std::uint64_t resourceId, GeometryCacheHandle& output) const noexcept
    {
        output = {};
        if (!created()) return GeometryCachePolicyCheck::NotCreated;
        if (!resourceId || resourceId == geometryCacheInvalid) return GeometryCachePolicyCheck::InvalidArgument;
        for (std::size_t i = 0; i < mLimits.maxEntries; ++i)
            if (mSlots[i].resource == resourceId && mSlots[i].state != GeometryCacheSlotState::Free)
            {
                if (mSlots[i].state != GeometryCacheSlotState::Live) return GeometryCachePolicyCheck::Removed;
                output = handle(i); return GeometryCachePolicyCheck::Ready;
            }
        return GeometryCachePolicyCheck::NotRegistered;
    }
    GeometryCachePolicyCheck registerResource(std::uint64_t resourceId, GeometryCacheHandle& output) noexcept
    {
        const auto existing = lookupResource(resourceId, output);
        if (existing == GeometryCachePolicyCheck::Ready) return GeometryCachePolicyCheck::AlreadyRegistered;
        if (existing == GeometryCachePolicyCheck::Removed) return GeometryCachePolicyCheck::Protected;
        if (existing != GeometryCachePolicyCheck::NotRegistered) return existing;
        bool exhausted = false;
        for (std::size_t i = 0; i < mLimits.maxEntries; ++i)
        {
            auto& entry = mSlots[i];
            if (entry.state != GeometryCacheSlotState::Free) continue;
            if (!canAdvance(entry.generation) || !canAdvance(entry.physicalRevision)) { exhausted = true; continue; }
            ++entry.generation; entry.resource = resourceId; entry.state = GeometryCacheSlotState::Live;
            output = handle(i); return GeometryCachePolicyCheck::Ready;
        }
        return exhausted ? GeometryCachePolicyCheck::Overflow : GeometryCachePolicyCheck::SlotsFull;
    }
    GeometryCachePolicyCheck remove(GeometryCacheHandle value) noexcept
    {
        const auto check = validate(value);
        if (check != GeometryCachePolicyCheck::Ready) return check;
        mSlots[value.slot].state = GeometryCacheSlotState::Retiring;
        return GeometryCachePolicyCheck::Ready;
    }
    // Caller assertion: every submitted GPU version/consumer hold for this slot
    // is retired. This method checks only CPU reservations and logical identity.
    GeometryCachePolicyCheck releaseRetired(GeometryCacheHandle value) noexcept
    {
        const auto check = current(value);
        if (check != GeometryCachePolicyCheck::Ready) return check;
        auto& entry = mSlots[value.slot];
        if (entry.state == GeometryCacheSlotState::Free) return GeometryCachePolicyCheck::Removed;
        if (entry.state != GeometryCacheSlotState::Retiring || entry.cpuSnapshots) return GeometryCachePolicyCheck::Protected;
        entry.resource = 0; entry.state = GeometryCacheSlotState::Free;
        // Never clear generation or physicalRevision: slot+1 remains the same
        // physical resource key across arbitrarily many logical resource IDs.
        return GeometryCachePolicyCheck::Ready;
    }

    GeometryCachePolicyCheck reserveCpu(GeometryCacheHandle value, std::uint64_t bytes,
        GeometryCpuReservation& output) noexcept
    {
        output = {}; const auto check = validate(value);
        if (check != GeometryCachePolicyCheck::Ready) return check;
        if (!bytes || bytes == geometryCacheInvalid) return GeometryCachePolicyCheck::InvalidArgument;
        if (bytes > mLimits.maxCpuBytes - mCpuBytes) return GeometryCachePolicyCheck::CpuBudgetExhausted;
        if (mCpuSnapshots == mLimits.maxCpuSnapshots) return GeometryCachePolicyCheck::CpuSnapshotsFull;
        if (!canAdvance(mLastReservation)) return GeometryCachePolicyCheck::Overflow;
        for (auto& entry : mReservations) if (!entry.active)
        {
            output = {mOwner, mEpoch, ++mLastReservation, value, bytes};
            entry.value = output; entry.active = true;
            ++mCpuSnapshots; mCpuBytes += bytes;
            auto& slotEntry = mSlots[value.slot]; ++slotEntry.cpuSnapshots; slotEntry.cpuBytes += bytes;
            if (mCpuBytes > mPeakCpuBytes) mPeakCpuBytes = mCpuBytes;
            return GeometryCachePolicyCheck::Ready;
        }
        return GeometryCachePolicyCheck::CpuSnapshotsFull;
    }
    GeometryCachePolicyCheck releaseCpu(GeometryCpuReservation value) noexcept
    {
        if (!created()) return GeometryCachePolicyCheck::NotCreated;
        auto* entry = reservation(value);
        if (!entry) return GeometryCachePolicyCheck::InvalidArgument;
        auto& slotEntry = mSlots[value.handle.slot];
        --mCpuSnapshots; mCpuBytes -= value.bytes;
        --slotEntry.cpuSnapshots; slotEntry.cpuBytes -= value.bytes;
        *entry = {}; return GeometryCachePolicyCheck::Ready;
    }
    // Only accounting is replaced. Before allocating a new snapshot, the
    // wrapper separately reserves/checks the OLD+NEW transient peak. Calling
    // this after capture must not hide an otherwise over-budget allocation.
    GeometryCachePolicyCheck replaceCpu(GeometryCpuReservation old, std::uint64_t bytes,
        GeometryCpuReservation& output) noexcept
    {
        output = {};
        if (!created()) return GeometryCachePolicyCheck::NotCreated;
        auto* entry = reservation(old);
        if (!entry) return GeometryCachePolicyCheck::InvalidArgument;
        const auto check = validate(old.handle);
        if (check != GeometryCachePolicyCheck::Ready) return check;
        if (!bytes || bytes == geometryCacheInvalid) return GeometryCachePolicyCheck::InvalidArgument;
        if (bytes > mLimits.maxCpuBytes - (mCpuBytes - old.bytes)) return GeometryCachePolicyCheck::CpuBudgetExhausted;
        if (!canAdvance(mLastReservation)) return GeometryCachePolicyCheck::Overflow;
        output = {mOwner, mEpoch, ++mLastReservation, old.handle, bytes};
        mCpuBytes = mCpuBytes - old.bytes + bytes;
        auto& slotEntry = mSlots[old.handle.slot]; slotEntry.cpuBytes = slotEntry.cpuBytes - old.bytes + bytes;
        entry->value = output;
        if (mCpuBytes > mPeakCpuBytes) mPeakCpuBytes = mCpuBytes;
        return GeometryCachePolicyCheck::Ready;
    }
    // Minted physical revisions are burned even if capture/enqueue later fails.
    // This is not a COPY submission or publication/completion certificate.
    GeometryCachePolicyCheck nextUpload(GeometryCacheHandle value, GeometryPhysicalUpload& output) noexcept
    {
        output = {}; const auto check = validate(value);
        if (check != GeometryCachePolicyCheck::Ready) return check;
        auto& entry = mSlots[value.slot];
        if (!canAdvance(entry.physicalRevision) || mPhysicalUploadsIssued == geometryCacheInvalid - 1)
            return GeometryCachePolicyCheck::Overflow;
        output = {static_cast<std::uint64_t>(value.slot) + 1, ++entry.physicalRevision};
        ++mPhysicalUploadsIssued; return GeometryCachePolicyCheck::Ready;
    }

    GeometryCacheSlotInfo slot(std::size_t index) const noexcept
    {
        if (!created() || index >= mLimits.maxEntries) return {};
        const auto& entry = mSlots[index];
        const auto state = entry.state == GeometryCacheSlotState::Free &&
            (!canAdvance(entry.generation) || !canAdvance(entry.physicalRevision)) ?
            GeometryCacheSlotState::Exhausted : entry.state;
        const auto value = state == GeometryCacheSlotState::Live || state == GeometryCacheSlotState::Retiring ? handle(index) : GeometryCacheHandle{};
        return {state, value, entry.resource, entry.generation, entry.physicalRevision, entry.cpuBytes, entry.cpuSnapshots};
    }
    GeometryCachePolicyStats stats() const noexcept
    {
        GeometryCachePolicyStats output;
        output.cpuSnapshots = mCpuSnapshots; output.cpuBytes = mCpuBytes;
        output.peakCpuBytes = mPeakCpuBytes; output.physicalUploadsIssued = mPhysicalUploadsIssued;
        if (created()) for (std::size_t i = 0; i < mLimits.maxEntries; ++i)
            switch (slot(i).state)
            {
            case GeometryCacheSlotState::Live: ++output.liveSlots; break;
            case GeometryCacheSlotState::Retiring: ++output.retiringSlots; break;
            case GeometryCacheSlotState::Free: ++output.freeSlots; break;
            case GeometryCacheSlotState::Exhausted: ++output.exhaustedSlots; break;
            case GeometryCacheSlotState::Invalid: break;
            }
        return output;
    }
};
}
