// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Bounded CPU policy only. Demand is interest, never payload or GPU-use proof.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include "firedodo_texture_producer_diagnostics.h"

namespace firedodo_native
{
enum class TextureCopyMiss
{
    Ready, Disabled, InvalidRequest, StaleEpoch, Closing, Poisoned,
    PendingCopy, PendingAdmission, NeedCpuPayload, UnsupportedSource,
    BusyProducer, InboxBudget, Capacity, RevisionMismatch, Removed, Expired,
    BusyDemand
};
inline const char* textureCopyMissName(TextureCopyMiss value) noexcept
{
    switch (value)
    {
#define FIREDODO_COPY_MISS_NAME(x) case TextureCopyMiss::x: return #x
        FIREDODO_COPY_MISS_NAME(Ready); FIREDODO_COPY_MISS_NAME(Disabled);
        FIREDODO_COPY_MISS_NAME(InvalidRequest); FIREDODO_COPY_MISS_NAME(StaleEpoch);
        FIREDODO_COPY_MISS_NAME(Closing); FIREDODO_COPY_MISS_NAME(Poisoned);
        FIREDODO_COPY_MISS_NAME(PendingCopy); FIREDODO_COPY_MISS_NAME(PendingAdmission);
        FIREDODO_COPY_MISS_NAME(NeedCpuPayload); FIREDODO_COPY_MISS_NAME(UnsupportedSource);
        FIREDODO_COPY_MISS_NAME(BusyProducer); FIREDODO_COPY_MISS_NAME(InboxBudget);
        FIREDODO_COPY_MISS_NAME(Capacity); FIREDODO_COPY_MISS_NAME(RevisionMismatch);
        FIREDODO_COPY_MISS_NAME(Removed); FIREDODO_COPY_MISS_NAME(Expired);
        FIREDODO_COPY_MISS_NAME(BusyDemand);
#undef FIREDODO_COPY_MISS_NAME
    }
    return "InvalidRequest";
}
enum class TextureReofferStatus
{
    Offered, NeedCpuPayload, UnsupportedSource, BusyProducer, InboxBudget,
    StaleEpoch, InvalidRequest, Disabled
};
enum class TextureReofferSource { None, CurrentRaw, SavedRaw, RetainedCpu };
enum class TextureBackingReason
{
    NotTried, Missing, Offered, Disabled, StaleEpoch, BusyProducer, FrameBudget, InboxBudget
};
inline const char* textureBackingReasonName(TextureBackingReason value) noexcept
{
    switch (value)
    {
#define FIREDODO_BACKING_REASON_NAME(x) case TextureBackingReason::x: return #x
        FIREDODO_BACKING_REASON_NAME(NotTried); FIREDODO_BACKING_REASON_NAME(Missing);
        FIREDODO_BACKING_REASON_NAME(Offered); FIREDODO_BACKING_REASON_NAME(Disabled);
        FIREDODO_BACKING_REASON_NAME(StaleEpoch); FIREDODO_BACKING_REASON_NAME(BusyProducer);
        FIREDODO_BACKING_REASON_NAME(FrameBudget); FIREDODO_BACKING_REASON_NAME(InboxBudget);
#undef FIREDODO_BACKING_REASON_NAME
    }
    return "Missing";
}
enum class ViewerTextureSource { GlUpload, CpuReoffer };
// Bounded observations: Unknown does not mean that pixels were never retained.
enum class TextureBackingProvenance { Unknown, Retained, Evicted, Invalidated, Rejected, Mismatch };
enum class TextureBackingReject
{
    None, Oversize, UnsupportedFormat, UnsupportedLayout, InvalidSnapshot, Disabled, ProtectedCapacity
};
inline const char* textureBackingProvenanceName(TextureBackingProvenance value) noexcept
{
    switch (value)
    {
#define FIREDODO_BACKING_PROVENANCE_NAME(x) case TextureBackingProvenance::x: return #x
        FIREDODO_BACKING_PROVENANCE_NAME(Unknown); FIREDODO_BACKING_PROVENANCE_NAME(Retained);
        FIREDODO_BACKING_PROVENANCE_NAME(Evicted); FIREDODO_BACKING_PROVENANCE_NAME(Invalidated);
        FIREDODO_BACKING_PROVENANCE_NAME(Rejected); FIREDODO_BACKING_PROVENANCE_NAME(Mismatch);
#undef FIREDODO_BACKING_PROVENANCE_NAME
    }
    return "Unknown";
}
inline const char* textureBackingRejectName(TextureBackingReject value) noexcept
{
    switch (value)
    {
#define FIREDODO_BACKING_REJECT_NAME(x) case TextureBackingReject::x: return #x
        FIREDODO_BACKING_REJECT_NAME(None); FIREDODO_BACKING_REJECT_NAME(Oversize);
        FIREDODO_BACKING_REJECT_NAME(UnsupportedFormat); FIREDODO_BACKING_REJECT_NAME(UnsupportedLayout);
        FIREDODO_BACKING_REJECT_NAME(InvalidSnapshot); FIREDODO_BACKING_REJECT_NAME(Disabled);
        FIREDODO_BACKING_REJECT_NAME(ProtectedCapacity);
#undef FIREDODO_BACKING_REJECT_NAME
    }
    return "InvalidSnapshot";
}
// Metadata observations only: none of these fields grants payload admission,
// proves current GL contents, or identifies why an unobserved old upload vanished.
enum class TextureSourceClass { Unknown, Local, Media, Dynamic, Fetched, LOD };
enum class TextureSourceGate
{
    NotObserved, BaseUnsupported, InvalidRequest, Disabled, StaleEpoch, Closing,
    CreatePending, WorkerOwned, NoGlTexture, ExplicitFormat, FrameBudget,
    RawUnsupported, PrepareRejected, PublicationRejected, Offered, RetainedFallback, Count
};
enum class TextureCpuEligibility
{
    NotObserved, Absent, CurrentInvalid, Duplicate, NoData, InvalidExtent,
    InvalidComponents, InvalidDiscard, InvalidStorage, TextureByteLimit, FrameByteLimit, Eligible
};
inline const char* textureSourceClassName(TextureSourceClass value) noexcept
{
    switch (value)
    {
#define FIREDODO_SOURCE_CLASS(x) case TextureSourceClass::x: return #x
        FIREDODO_SOURCE_CLASS(Unknown); FIREDODO_SOURCE_CLASS(Local); FIREDODO_SOURCE_CLASS(Media);
        FIREDODO_SOURCE_CLASS(Dynamic); FIREDODO_SOURCE_CLASS(Fetched); FIREDODO_SOURCE_CLASS(LOD);
#undef FIREDODO_SOURCE_CLASS
    }
    return "Unknown";
}
inline const char* textureSourceGateName(TextureSourceGate value) noexcept
{
    switch (value)
    {
#define FIREDODO_SOURCE_GATE(x) case TextureSourceGate::x: return #x
        FIREDODO_SOURCE_GATE(NotObserved); FIREDODO_SOURCE_GATE(BaseUnsupported);
        FIREDODO_SOURCE_GATE(InvalidRequest); FIREDODO_SOURCE_GATE(Disabled); FIREDODO_SOURCE_GATE(StaleEpoch);
        FIREDODO_SOURCE_GATE(Closing); FIREDODO_SOURCE_GATE(CreatePending); FIREDODO_SOURCE_GATE(WorkerOwned);
        FIREDODO_SOURCE_GATE(NoGlTexture); FIREDODO_SOURCE_GATE(ExplicitFormat); FIREDODO_SOURCE_GATE(FrameBudget);
        FIREDODO_SOURCE_GATE(RawUnsupported); FIREDODO_SOURCE_GATE(PrepareRejected);
        FIREDODO_SOURCE_GATE(PublicationRejected); FIREDODO_SOURCE_GATE(Offered); FIREDODO_SOURCE_GATE(RetainedFallback);
        FIREDODO_SOURCE_GATE(Count);
#undef FIREDODO_SOURCE_GATE
    }
    return "NotObserved";
}
inline const char* textureCpuEligibilityName(TextureCpuEligibility value) noexcept
{
    switch (value)
    {
#define FIREDODO_CPU_ELIGIBILITY(x) case TextureCpuEligibility::x: return #x
        FIREDODO_CPU_ELIGIBILITY(NotObserved); FIREDODO_CPU_ELIGIBILITY(Absent);
        FIREDODO_CPU_ELIGIBILITY(CurrentInvalid); FIREDODO_CPU_ELIGIBILITY(Duplicate);
        FIREDODO_CPU_ELIGIBILITY(NoData); FIREDODO_CPU_ELIGIBILITY(InvalidExtent);
        FIREDODO_CPU_ELIGIBILITY(InvalidComponents); FIREDODO_CPU_ELIGIBILITY(InvalidDiscard);
        FIREDODO_CPU_ELIGIBILITY(InvalidStorage); FIREDODO_CPU_ELIGIBILITY(TextureByteLimit);
        FIREDODO_CPU_ELIGIBILITY(FrameByteLimit); FIREDODO_CPU_ELIGIBILITY(Eligible);
#undef FIREDODO_CPU_ELIGIBILITY
    }
    return "NotObserved";
}
inline TextureCpuEligibility classifyTextureCpuRaw(bool hasData, std::uint32_t width,
    std::uint32_t height, unsigned components, int discard, std::uint64_t dataBytes,
    std::uint32_t maxExtent, std::uint64_t maxTextureBytes) noexcept
{
    if (!hasData) return TextureCpuEligibility::NoData;
    if (!width || !height || width > maxExtent || height > maxExtent) return TextureCpuEligibility::InvalidExtent;
    if (components != 3 && components != 4) return TextureCpuEligibility::InvalidComponents;
    if (discard < 0 || discard > 31) return TextureCpuEligibility::InvalidDiscard;
    const auto pixels = static_cast<std::uint64_t>(width) * height;
    if (pixels > (std::numeric_limits<std::uint64_t>::max)() / 4) return TextureCpuEligibility::TextureByteLimit;
    if (dataBytes != pixels * components) return TextureCpuEligibility::InvalidStorage;
    if (pixels * 4 > maxTextureBytes) return TextureCpuEligibility::TextureByteLimit;
    return TextureCpuEligibility::Eligible;
}
struct TextureSourceDiagnostics
{
    TextureSourceClass sourceClass = TextureSourceClass::Unknown;
    TextureSourceGate gate = TextureSourceGate::NotObserved;
    TextureCpuEligibility currentRaw = TextureCpuEligibility::NotObserved;
    TextureCpuEligibility savedRaw = TextureCpuEligibility::NotObserved;
    int fetchedType = -1;
    bool currentPointer = false, currentValid = false, savedPointer = false;
    TextureProducerSnapshot producer;
};
struct TextureReofferResult
{
    TextureReofferStatus status = TextureReofferStatus::NeedCpuPayload;
    TextureReofferSource source = TextureReofferSource::None;
    // RGBA admission work charged to the caller's byte/job budget. Retained
    // immutable replay charges the same work without copying its pixel buffer.
    std::uint64_t bytes = 0, copiedBytes = 0, revision = 0;
    TextureBackingReason backingReason = TextureBackingReason::NotTried;
    TextureBackingProvenance backingProvenance = TextureBackingProvenance::Unknown;
    TextureBackingReject backingReject = TextureBackingReject::None;
    // These are interest flags, not proof that payload bytes exist.
    bool backingVisible = false, backingWanted = false;
    std::uint64_t backingRevision = 0, backingUploadStamp = 0;
    std::uint32_t width = 0, height = 0;
    unsigned components = 0;
    int rawDiscard = -1; // Observed CPU metadata, not a resident-GL mip witness.
    TextureSourceDiagnostics sourceDiagnostics;
};
struct NativeCopyTextureLookup
{
    TextureCopyMiss reason = TextureCopyMiss::NeedCpuPayload;
    std::uint64_t resource = 0, epoch = 0, publishedRevision = 0, pendingRevision = 0;
    unsigned rawDiscard = 0;
    ViewerTextureSource source = ViewerTextureSource::GlUpload;
    bool wanted = false;
};

class TextureWantedSet
{
public:
    static constexpr std::size_t maxResources = 32;
    static constexpr std::uint64_t maxTtlFrames = 120;
    static constexpr std::uint64_t invalid = (std::numeric_limits<std::uint64_t>::max)();
private:
    std::array<std::uint64_t, maxResources> mResources{};
    std::size_t mCount = 0, mCapacity = maxResources;
    std::uint64_t mEpoch = 0, mOwner = 0, mFrame = 0, mDeadline = 0;
    bool active(std::uint64_t epoch, std::uint64_t frame) const noexcept
    { return mOwner && epoch == mEpoch && frame >= mFrame && frame != invalid && frame < mDeadline; }
public:
    TextureCopyMiss configure(std::uint64_t epoch, std::size_t capacity = maxResources) noexcept
    {
        if (!epoch || epoch == invalid || !capacity || capacity > maxResources)
            return TextureCopyMiss::InvalidRequest;
        mResources = {}; mCount = 0; mCapacity = capacity;
        mEpoch = epoch; mOwner = mFrame = mDeadline = 0;
        return TextureCopyMiss::Ready;
    }
    TextureCopyMiss advance(std::uint64_t epoch, std::uint64_t frame) noexcept
    {
        if (!mEpoch || epoch != mEpoch) return TextureCopyMiss::StaleEpoch;
        if (frame == invalid || frame < mFrame) return TextureCopyMiss::InvalidRequest;
        mFrame = frame;
        if (mOwner && frame >= mDeadline) clear();
        return TextureCopyMiss::Ready;
    }
    // Complete replacement is atomic. Capacity failure never installs a prefix.
    TextureCopyMiss replace(std::uint64_t owner, std::uint64_t epoch, std::uint64_t frame,
        std::uint64_t deadline, const std::uint64_t* resources, std::size_t count) noexcept
    {
        if (!mEpoch || epoch != mEpoch) return TextureCopyMiss::StaleEpoch;
        if (!owner || owner == invalid || frame == invalid || frame < mFrame ||
            deadline == invalid || deadline <= frame || deadline - frame > maxTtlFrames ||
            (!resources && count)) return TextureCopyMiss::InvalidRequest;
        if (count > maxResources) return TextureCopyMiss::Capacity;
        if (active(epoch, frame) && mOwner != owner) return TextureCopyMiss::BusyDemand;
        std::array<std::uint64_t, maxResources> next{};
        std::size_t size = 0;
        for (std::size_t n = 0; n < count; ++n)
        {
            const auto value = resources[n];
            if (!value || value == invalid) return TextureCopyMiss::InvalidRequest;
            bool duplicate = false;
            for (std::size_t i = 0; i < size; ++i) duplicate = duplicate || next[i] == value;
            if (duplicate) continue;
            if (size == mCapacity) return TextureCopyMiss::Capacity;
            next[size++] = value;
        }
        mResources = next; mCount = size; mOwner = size ? owner : 0;
        mDeadline = deadline; mFrame = frame;
        return TextureCopyMiss::Ready;
    }
    bool contains(std::uint64_t resource, std::uint64_t epoch, std::uint64_t frame) const noexcept
    {
        if (!active(epoch, frame) || !resource) return false;
        for (std::size_t i = 0; i < mCount; ++i) if (mResources[i] == resource) return true;
        return false;
    }
    std::size_t size(std::uint64_t epoch, std::uint64_t frame) const noexcept
    { return active(epoch, frame) ? mCount : 0; }
    std::uint64_t owner(std::uint64_t epoch, std::uint64_t frame) const noexcept
    { return active(epoch, frame) ? mOwner : 0; }
    bool remove(std::uint64_t resource) noexcept
    {
        for (std::size_t i = 0; i < mCount; ++i)
            if (mResources[i] == resource)
            {
                for (std::size_t n = i + 1; n < mCount; ++n) mResources[n - 1] = mResources[n];
                mResources[--mCount] = 0;
                if (!mCount) mOwner = 0;
                return true;
            }
        return false;
    }
    void clear(std::uint64_t ownerValue = 0) noexcept
    {
        if (ownerValue && ownerValue != mOwner) return;
        mResources = {}; mCount = 0; mOwner = mDeadline = 0;
    }
};

enum class TexturePacketChoice { Selected, Unavailable, Capacity, Invalid };
// Scan the entire source pool. Unavailable early draws consume no packet slots.
// Callers must report scanned/selected/skipped and never label this full scene.
class TextureDiagnosticPacket
{
public:
    static constexpr std::size_t maxDraws = 8, maxResources = 16;
    static constexpr std::size_t none = (std::numeric_limits<std::size_t>::max)();
private:
    std::array<std::size_t, maxDraws> mDraws{};
    std::array<std::uint64_t, maxResources> mResources{};
    std::size_t mScanned = 0, mSelected = 0, mCount = 0;
    std::size_t mUnavailable = 0, mCapacity = 0, mInvalid = 0;
public:
    TexturePacketChoice consider(std::size_t sourceDraw, const std::uint64_t* resources,
        std::size_t count, bool usable) noexcept
    {
        ++mScanned;
        if (!usable) { ++mUnavailable; return TexturePacketChoice::Unavailable; }
        if (!resources || !count || count > 256 || sourceDraw == none)
            { ++mInvalid; return TexturePacketChoice::Invalid; }
        auto next = mResources; auto size = mCount;
        for (std::size_t n = 0; n < count; ++n)
        {
            const auto value = resources[n];
            if (!value || value == TextureWantedSet::invalid)
                { ++mInvalid; return TexturePacketChoice::Invalid; }
            bool duplicate = false;
            for (std::size_t i = 0; i < size; ++i) duplicate = duplicate || next[i] == value;
            if (duplicate) continue;
            if (size == maxResources) { ++mCapacity; return TexturePacketChoice::Capacity; }
            next[size++] = value;
        }
        if (mSelected == maxDraws) { ++mCapacity; return TexturePacketChoice::Capacity; }
        mDraws[mSelected++] = sourceDraw; mResources = next; mCount = size;
        return TexturePacketChoice::Selected;
    }
    std::size_t sourceDraws() const noexcept { return mScanned; }
    std::size_t selectedDraws() const noexcept { return mSelected; }
    std::size_t skippedUnavailable() const noexcept { return mUnavailable; }
    std::size_t skippedCapacity() const noexcept { return mCapacity; }
    std::size_t invalidDraws() const noexcept { return mInvalid; }
    std::size_t selectedIndex(std::size_t i) const noexcept { return i < mSelected ? mDraws[i] : none; }
    const std::uint64_t* resources() const noexcept { return mResources.data(); }
    std::size_t resourceCount() const noexcept { return mCount; }
};
}
