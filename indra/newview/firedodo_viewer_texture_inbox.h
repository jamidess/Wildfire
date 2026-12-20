// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Bounded CPU-only producer handoff. No GL, D3D, bridge pointers or settings.
// A Prepared reservation owns its copied bytes before GL upload; publish it
// only after the existing GL upload succeeds. Every other exit releases it.
#pragma once
#include "firedodo_native_sky_texture.h"
#include "firedodo_native_texture_demand.h"
#include "firedodo_viewer_texture_backing.h"
#include "firedodo_texture_prepare_reason.h"
#include <atomic>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace firedodo_native
{
struct ViewerTextureInboxLimits
{
    std::uint64_t maxBytes = 32ull * 1024 * 1024;
    std::uint64_t maxTextureBytes = 8ull * 1024 * 1024;
    std::size_t maxJobs = 32, maxEntries = 128;
    std::uint32_t maxExtent = 4096;
    std::uint64_t backingBytes = ViewerTextureBacking::maxBytes;
    std::size_t backingEntries = ViewerTextureBacking::maxEntries;
};
struct ViewerTextureInboxTelemetry
{
    std::uint64_t bytes = 0, prepared = 0, queued = 0, accepted = 0;
    std::uint64_t rejected = 0, coalesced = 0, stale = 0, removed = 0, resets = 0;
    std::uint64_t priorityDrops = 0, wantedPops = 0;
    std::uint64_t uploads = 0, backingReplays = 0, backingMisses = 0;
    bool enabled = false;
};

class ViewerTextureInbox
{
public:
    static constexpr std::size_t maxVisibleAttemptsPerFrame = ViewerTextureBacking::maxVisibleAttemptsPerFrame;
    static constexpr std::size_t maxVisibleTouchesPerFrame = ViewerTextureBacking::maxVisibleTouchesPerFrame;
    enum class EventKind { Update, Remove, Reset };
    struct Event
    {
        EventKind kind = EventKind::Update;
        std::uint64_t resource = 0, epoch = 0, generation = 0, revision = 0;
        unsigned discard = 0;
        ViewerTextureSource source = ViewerTextureSource::GlUpload;
        SkyTextureSnapshot snapshot;
    };
private:
    struct Entry
    {
        std::uint64_t resource = 0, tag = 0, sequence = 0, bytes = 0, highestPublished = 0, uploadStamp = 0;
        std::size_t prepared = 0, uploading = 0;
        bool pending = false, removed = false;
        Event event;
    };
    struct State
    {
        explicit State(ViewerTextureInboxLimits value) : limits(value), entries(value.maxEntries),
            backing(value.backingBytes, value.backingEntries) {}
        ViewerTextureInboxLimits limits;
        mutable std::mutex mutex;
        std::atomic<bool> enabled{false};
        std::atomic<std::uint64_t> epoch{0};
        std::uint64_t generation = 1, nextSequence = 1, nextTag = 1, nextUploadStamp = 1;
        std::size_t jobs = 0;
        bool resetPending = false;
        std::vector<Entry> entries;
        ViewerTextureBacking backing;
        ViewerTextureInboxTelemetry stats;
        TextureWantedSet wanted;
        std::uint64_t frame = 0;
        static constexpr auto invalid = (std::numeric_limits<std::uint64_t>::max)();
        void dropPending(Entry& entry) noexcept
        {
            if (!entry.pending) return;
            stats.bytes -= entry.bytes;
            --jobs; --stats.queued;
            entry.bytes = 0; entry.pending = false; entry.event = {};
        }
        void releasePrepared(std::uint64_t tag, std::uint64_t bytes) noexcept
        {
            std::lock_guard<std::mutex> guard(mutex);
            stats.bytes -= bytes; --stats.prepared; --jobs;
            for (auto& entry : entries)
                if (entry.tag == tag)
                {
                    if (entry.prepared) --entry.prepared;
                    if (!entry.pending && !entry.prepared && !entry.uploading) entry = {};
                    break;
                }
        }
        void releaseUpload(std::uint64_t tag) noexcept
        {
            std::lock_guard<std::mutex> guard(mutex);
            --stats.uploads;
            for (auto& entry : entries)
                if (entry.tag == tag)
                {
                    if (entry.uploading) --entry.uploading;
                    if (!entry.pending && !entry.prepared && !entry.uploading) entry = {};
                    break;
                }
        }
        void resetEntries() noexcept
        {
            for (auto& entry : entries) { dropPending(entry); entry = {}; }
            backing.clear();
            ++stats.resets;
        }
        void requestReset() noexcept
        {
            resetEntries();
            wanted.clear();
            if (generation == invalid - 1) enabled.store(false, std::memory_order_release);
            else ++generation;
            resetPending = true;
        }
        bool isWanted(std::uint64_t resource) const noexcept
        { return wanted.contains(resource, epoch.load(std::memory_order_relaxed), frame); }
        bool dropLowPriorityPending(std::uint64_t protectedResource) noexcept
        {
            Entry* oldest = nullptr;
            for (auto& entry : entries)
                if (entry.pending && !entry.prepared && !entry.uploading && entry.resource != protectedResource &&
                    entry.event.kind == EventKind::Update && !isWanted(entry.resource) &&
                    (!oldest || entry.sequence < oldest->sequence)) oldest = &entry;
            if (!oldest) return false;
            dropPending(*oldest); *oldest = {}; ++stats.priorityDrops;
            return true;
        }
    };
    static void applyBackingInfo(TextureReofferResult& result, const ViewerTextureBackingInfo& info) noexcept
    {
        result.backingProvenance = info.provenance; result.backingReject = info.reject;
        result.backingVisible = info.visible; result.backingWanted = info.wanted;
        result.backingRevision = info.revision; result.backingUploadStamp = info.uploadStamp;
    }
    std::shared_ptr<State> mState;
    inline static std::atomic<std::uint64_t> sNextResource{1};

public:
    class UploadAttempt
    {
        friend class ViewerTextureInbox;
        std::shared_ptr<State> state;
        std::uint64_t tag = 0, value = 0;
        // Immutable observation context, captured under beginUpload's existing
        // mutex even when admission later fails. It never changes stamp()/bool.
        std::uint64_t observedEpoch = 0, observedGeneration = 0, observedValue = 0;
        void release() noexcept
        {
            if (state) state->releaseUpload(tag);
            state.reset(); value = 0;
        }
    public:
        UploadAttempt() = default;
        UploadAttempt(const UploadAttempt&) = delete;
        UploadAttempt& operator=(const UploadAttempt&) = delete;
        UploadAttempt(UploadAttempt&& other) noexcept
            : state(std::move(other.state)), tag(other.tag), value(other.value),
              observedEpoch(other.observedEpoch), observedGeneration(other.observedGeneration),
              observedValue(other.observedValue) { other.value = 0; }
        UploadAttempt& operator=(UploadAttempt&& other) noexcept
        {
            if (this != &other)
            { release(); state = std::move(other.state); tag = other.tag; value = other.value;
              observedEpoch = other.observedEpoch; observedGeneration = other.observedGeneration;
              observedValue = other.observedValue; other.value = 0; }
            return *this;
        }
        ~UploadAttempt() { release(); }
        explicit operator bool() const noexcept { return state != nullptr && value != 0; }
        std::uint64_t stamp() const noexcept { return value; }
        std::uint64_t contextEpoch() const noexcept { return observedEpoch; }
        std::uint64_t contextGeneration() const noexcept { return observedGeneration; }
        std::uint64_t observedStamp() const noexcept { return observedValue; }
    };

    class Prepared
    {
        friend class ViewerTextureInbox;
        std::shared_ptr<State> state;
        Event event;
        std::uint64_t tag = 0, bytes = 0, uploadStamp = 0;
        bool reserved = false;
        void release() noexcept
        {
            // publish takes an rvalue REFERENCE; the caller can keep this
            // object alive after rejection. Free pixels before returning its
            // byte reservation, not merely when that caller later destroys it.
            event = {};
            if (reserved && state) state->releasePrepared(tag, bytes);
            reserved = false; state.reset();
        }
    public:
        Prepared() = default;
        Prepared(const Prepared&) = delete;
        Prepared& operator=(const Prepared&) = delete;
        Prepared(Prepared&& other) noexcept
            : state(std::move(other.state)), event(std::move(other.event)),
              tag(other.tag), bytes(other.bytes), uploadStamp(other.uploadStamp), reserved(other.reserved)
        { other.reserved = false; }
        Prepared& operator=(Prepared&& other) noexcept
        {
            if (this != &other)
            {
                release(); state = std::move(other.state); event = std::move(other.event);
                tag = other.tag; bytes = other.bytes; uploadStamp = other.uploadStamp;
                reserved = other.reserved; other.reserved = false;
            }
            return *this;
        }
        ~Prepared() { release(); }
        explicit operator bool() const noexcept { return reserved && state != nullptr; }
        std::uint64_t revision() const noexcept { return event.revision; }
        std::uint64_t ownedBytes() const noexcept
        {
            std::uint64_t count = 0;
            for (const auto& mip : event.snapshot.mips) count += mip.bytes.size();
            return count;
        }
    };

    explicit ViewerTextureInbox(ViewerTextureInboxLimits limits = {})
    {
        if (!limits.maxBytes || !limits.maxTextureBytes || limits.maxTextureBytes > limits.maxBytes ||
            !limits.maxJobs || !limits.maxEntries || limits.maxEntries > 4096 ||
            !limits.maxExtent || limits.maxExtent > 8192 ||
            limits.backingBytes > ViewerTextureBacking::maxBytes ||
            limits.backingEntries > ViewerTextureBacking::maxEntries ||
            (!limits.backingBytes != !limits.backingEntries)) throw std::invalid_argument("texture inbox limits");
        mState = std::make_shared<State>(limits);
    }
    ViewerTextureInbox(const ViewerTextureInbox&) = delete;
    ViewerTextureInbox& operator=(const ViewerTextureInbox&) = delete;
    // Process-lifetime CPU service: late texture destruction must not touch a
    // destroyed mutex/service. No GPU owner is stored here.
    static ViewerTextureInbox& instance()
    {
        static auto* inbox = new ViewerTextureInbox();
        return *inbox;
    }
    static std::uint64_t allocateResourceToken() noexcept
    {
        auto value = sNextResource.load(std::memory_order_relaxed);
        while (value && value != State::invalid)
            if (sNextResource.compare_exchange_weak(value, value + 1,
                std::memory_order_relaxed, std::memory_order_relaxed)) return value;
        return 0;
    }
    ViewerTextureInboxLimits limits() const noexcept { return mState->limits; }
    bool enabled() const noexcept { return mState->enabled.load(std::memory_order_acquire); }
    std::uint64_t epoch() const noexcept { return mState->epoch.load(std::memory_order_acquire); }
    std::uint64_t generation() const noexcept
    {
        std::lock_guard<std::mutex> guard(mState->mutex);
        return mState->generation;
    }
    TextureCopyMiss pendingStatus(std::uint64_t resource, std::uint64_t deviceEpoch) const noexcept
    {
        auto& state = *mState;
        std::lock_guard<std::mutex> guard(state.mutex);
        if (!state.enabled.load(std::memory_order_relaxed)) return TextureCopyMiss::Disabled;
        if (deviceEpoch != state.epoch.load(std::memory_order_relaxed)) return TextureCopyMiss::StaleEpoch;
        for (const auto& entry : state.entries)
            if (entry.resource == resource)
            {
                if (entry.removed) return TextureCopyMiss::Removed;
                if (entry.pending || entry.prepared || entry.uploading) return TextureCopyMiss::PendingAdmission;
            }
        return TextureCopyMiss::NeedCpuPayload;
    }
    std::uint64_t pendingRevision(std::uint64_t resource, std::uint64_t deviceEpoch) const noexcept
    {
        auto& state = *mState;
        std::lock_guard<std::mutex> guard(state.mutex);
        if (!state.enabled.load(std::memory_order_relaxed) ||
            deviceEpoch != state.epoch.load(std::memory_order_relaxed)) return 0;
        for (const auto& entry : state.entries)
            if (entry.resource == resource && !entry.removed && entry.pending &&
                entry.event.kind == EventKind::Update) return entry.event.revision;
        return 0;
    }
    void configure(bool enabledValue, std::uint64_t deviceEpoch) noexcept
    {
        auto& state = *mState;
        std::lock_guard<std::mutex> guard(state.mutex);
        enabledValue = enabledValue && deviceEpoch && deviceEpoch != State::invalid;
        if (state.enabled.load(std::memory_order_relaxed) == enabledValue &&
            state.epoch.load(std::memory_order_relaxed) == deviceEpoch) return;
        state.enabled.store(false, std::memory_order_release);
        state.resetEntries();
        state.wanted.clear();
        if (deviceEpoch && deviceEpoch != State::invalid) (void)state.wanted.configure(deviceEpoch);
        state.frame = 0;
        if (state.generation == State::invalid - 1) { state.resetPending = true; return; }
        ++state.generation;
        state.epoch.store(deviceEpoch, std::memory_order_release);
        state.resetPending = enabledValue;
        state.enabled.store(enabledValue, std::memory_order_release);
    }
    TextureCopyMiss setWanted(std::uint64_t owner, std::uint64_t deviceEpoch,
        std::uint64_t frame, std::uint64_t deadline, const std::uint64_t* resources,
        std::size_t count) noexcept
    {
        auto& state = *mState;
        std::lock_guard<std::mutex> guard(state.mutex);
        if (!state.enabled.load(std::memory_order_relaxed)) return TextureCopyMiss::Disabled;
        if (state.epoch.load(std::memory_order_relaxed) != deviceEpoch) return TextureCopyMiss::StaleEpoch;
        const auto result = state.wanted.replace(owner, deviceEpoch, frame, deadline, resources, count);
        if (result == TextureCopyMiss::Ready)
        { state.frame = frame; (void)state.backing.advanceFrame(frame); }
        return result;
    }
    void advanceWanted(std::uint64_t deviceEpoch, std::uint64_t frame) noexcept
    {
        auto& state = *mState;
        std::lock_guard<std::mutex> guard(state.mutex);
        if (state.wanted.advance(deviceEpoch, frame) == TextureCopyMiss::Ready)
        { state.frame = frame; (void)state.backing.advanceFrame(frame); }
    }
    void clearWanted(std::uint64_t owner = 0) noexcept
    {
        std::lock_guard<std::mutex> guard(mState->mutex);
        mState->wanted.clear(owner);
    }

    // Caller checks main-thread/render-interest eligibility. This never creates
    // payloads or entries, and never fetches, decodes or reads GL pixels.
    bool touchVisible(std::uint64_t resource, std::uint64_t frame) noexcept
    {
        if (!resource || resource == State::invalid || frame >= State::invalid - 1 || !enabled()) return false;
        auto& state = *mState;
        std::lock_guard<std::mutex> guard(state.mutex);
        if (!state.enabled.load(std::memory_order_relaxed) || frame < state.frame) return false;
        const auto epoch = state.epoch.load(std::memory_order_relaxed);
        if (state.wanted.advance(epoch, frame) != TextureCopyMiss::Ready) return false;
        state.frame = frame;
        return state.backing.touchVisible(resource, epoch, state.generation, frame);
    }

    // Call at every known GL upload start, including unsupported/failed
    // admissions. The token pins only bounded CPU bookkeeping, never a texture.
    UploadAttempt beginUpload(std::uint64_t resource) noexcept
    {
        UploadAttempt output;
        if (!resource || !enabled()) return output;
        auto& state = *mState;
        std::lock_guard<std::mutex> guard(state.mutex);
        // Disabled owners already have no bytes/history. Do not repopulate
        // provenance from unrelated GL work after an explicit disable/reset.
        if (!state.enabled.load(std::memory_order_relaxed)) return output;
        output.observedEpoch = state.epoch.load(std::memory_order_relaxed);
        output.observedGeneration = state.generation;
        state.backing.invalidate(resource, state.epoch.load(std::memory_order_relaxed), state.generation,
            state.nextUploadStamp == State::invalid ? 0 : state.nextUploadStamp);
        Entry* target = nullptr;
        Entry* free = nullptr;
        for (auto& entry : state.entries)
        {
            if (entry.resource == resource) target = &entry;
            if (!entry.resource && !free) free = &entry;
        }
        if (!target && !free && state.isWanted(resource) && state.dropLowPriorityPending(resource))
        {
            // The erased slot's old tag/content is gone. Recompute pointers
            // before reserving the new upload; never preempt prepared/uploading
            // work or Remove/Reset (dropLowPriorityPending enforces that).
            for (auto& entry : state.entries)
            {
                if (entry.resource == resource) target = &entry;
                if (!entry.resource && !free) free = &entry;
            }
        }
        if (state.nextUploadStamp == State::invalid)
        { state.requestReset(); state.enabled.store(false, std::memory_order_release); return output; }
        const auto stamp = state.nextUploadStamp++;
        output.observedValue = stamp;
        if (target) target->uploadStamp = stamp; // Reject older Prepared even on failure below.
        if (!state.enabled.load(std::memory_order_relaxed) || (target && target->removed) ||
            state.stats.uploads == state.limits.maxJobs || (!target && !free) ||
            state.nextTag == State::invalid) return output;
        if (!target) target = free;
        if (!target->resource) { target->resource = resource; target->tag = state.nextTag++; }
        target->uploadStamp = stamp; ++target->uploading; ++state.stats.uploads;
        output.state = mState; output.tag = target->tag; output.value = stamp;
        return output;
    }

    Prepared prepareRaw(std::uint64_t resource, const std::uint8_t* pixels, std::size_t byteCount,
        std::uint32_t width, std::uint32_t height, unsigned components, unsigned discard = 0,
        ViewerTextureSource source = ViewerTextureSource::GlUpload, std::uint64_t uploadStamp = 0) noexcept
    {
        TexturePrepareRawReason ignored = TexturePrepareRawReason::NotObserved;
        return prepareRaw(resource, pixels, byteCount, width, height, components, discard, source, uploadStamp, ignored);
    }
    Prepared prepareRaw(std::uint64_t resource, const std::uint8_t* pixels, std::size_t byteCount,
        std::uint32_t width, std::uint32_t height, unsigned components, unsigned discard,
        ViewerTextureSource source, std::uint64_t uploadStamp, TexturePrepareRawReason& reason) noexcept
    {
        reason = TexturePrepareRawReason::NotObserved;
        Prepared output;
        UploadAttempt implicitUpload;
        if (source == ViewerTextureSource::GlUpload && !uploadStamp)
        {
            implicitUpload = beginUpload(resource);
            if (!implicitUpload) { reason = TexturePrepareRawReason::UploadUnavailable; return output; }
            uploadStamp = implicitUpload.stamp();
        }
        auto& state = *mState;
        if (!enabled()) { reason = TexturePrepareRawReason::Disabled; return output; }
        const auto count = static_cast<std::uint64_t>(width) * height;
        const auto bytes = count * 4;
        if (!resource) { reason = TexturePrepareRawReason::InvalidResource; return output; }
        if (!pixels) { reason = TexturePrepareRawReason::NullPixels; return output; }
        if (!width || !height || width > state.limits.maxExtent || height > state.limits.maxExtent)
        { reason = TexturePrepareRawReason::InvalidExtent; return output; }
        if (components != 3 && components != 4)
        { reason = TexturePrepareRawReason::UnsupportedComponents; return output; }
        if (byteCount != count * components)
        { reason = TexturePrepareRawReason::ByteCountMismatch; return output; }
        if (bytes > state.limits.maxTextureBytes)
        { reason = TexturePrepareRawReason::TextureByteLimit; return output; }
        if (discard > 31) { reason = TexturePrepareRawReason::DiscardOutOfRange; return output; }
        {
            std::lock_guard<std::mutex> guard(state.mutex);
            if (!state.enabled.load(std::memory_order_relaxed))
            { ++state.stats.rejected; reason = TexturePrepareRawReason::Disabled; return output; }
            if (state.nextSequence == State::invalid)
            { ++state.stats.rejected; reason = TexturePrepareRawReason::SequenceExhausted; return output; }
            if (state.nextTag == State::invalid)
            { ++state.stats.rejected; reason = TexturePrepareRawReason::TagExhausted; return output; }
            Entry* target = nullptr;
            Entry* free = nullptr;
            for (auto& entry : state.entries)
            {
                if (entry.resource == resource) target = &entry;
                if (!entry.resource && !free) free = &entry;
            }
            if (source == ViewerTextureSource::GlUpload &&
                (!target || !target->uploading || target->uploadStamp != uploadStamp))
            { ++state.stats.stale; reason = TexturePrepareRawReason::StaleUpload; return output; }
            if (source == ViewerTextureSource::CpuReoffer && target && target->uploading)
            { ++state.stats.rejected; reason = TexturePrepareRawReason::BusyUpload; return output; }
            if (target && target->removed)
            { ++state.stats.stale; reason = TexturePrepareRawReason::Removed; return output; }
            const bool priority = state.isWanted(resource);
            if (!target && !free && priority && state.dropLowPriorityPending(resource))
                for (auto& entry : state.entries) if (!entry.resource) { free = &entry; break; }
            if (!target) target = free;
            if (!target) { ++state.stats.rejected; reason = TexturePrepareRawReason::EntriesFull; return output; }
            // Wanted work may replace only unrelated, unclaimed pending CPU
            // updates. Prepared workers and Remove/Reset are never preempted.
            while (priority && (state.jobs == state.limits.maxJobs ||
                bytes > state.limits.maxBytes - state.stats.bytes) && state.dropLowPriorityPending(resource)) {}
            if (state.jobs == state.limits.maxJobs)
            { ++state.stats.rejected; reason = TexturePrepareRawReason::JobsFull; return output; }
            if (bytes > state.limits.maxBytes - state.stats.bytes)
            { ++state.stats.rejected; reason = TexturePrepareRawReason::ByteBudget; return output; }
            if (!target->resource) { target->resource = resource; target->tag = state.nextTag++; }
            ++target->prepared;
            ++state.jobs; ++state.stats.prepared; state.stats.bytes += bytes;
            output.state = mState; output.tag = target->tag; output.bytes = bytes; output.reserved = true;
            output.uploadStamp = target->uploadStamp;
            output.event.resource = resource;
            output.event.epoch = state.epoch.load(std::memory_order_relaxed);
            output.event.generation = state.generation;
            output.event.revision = state.nextSequence++;
            output.event.discard = discard;
            output.event.source = source;
        }
        try
        {
            auto& snapshot = output.event.snapshot;
            snapshot.resource = resource; snapshot.revision = output.event.revision;
            snapshot.format = SkyTextureFormat::LinearRGBA8;
            snapshot.filter = SkyTextureFilter::Linear;
            snapshot.lastMip = 0;
            snapshot.mips.resize(1);
            auto& mip = snapshot.mips[0]; mip.width = width; mip.height = height;
            mip.bytes.resize(static_cast<std::size_t>(bytes));
            if (components == 4) std::memcpy(mip.bytes.data(), pixels, static_cast<std::size_t>(bytes));
            else for (std::size_t index = 0; index < static_cast<std::size_t>(count); ++index)
            {
                std::memcpy(mip.bytes.data() + index * 4, pixels + index * 3, 3);
                mip.bytes[index * 4 + 3] = 255;
            }
            reason = TexturePrepareRawReason::Prepared;
            return output;
        }
        catch (...) { reason = TexturePrepareRawReason::PayloadConstructionFailed; return Prepared{}; }
    }

    bool publish(Prepared&& prepared) noexcept
    {
        if (!prepared || prepared.state.get() != mState.get()) return false;
        auto& state = *mState;
        // Sharing converts this already owned pixel buffer to const storage;
        // it does not copy the full image. Allocation failure simply declines
        // retention, and must not resurrect an older backing.
        bool shareable = false;
        try { shareSkyTextureMips(prepared.event.snapshot); shareable = true; }
        catch (...) {}
        bool accepted = false;
        {
            std::lock_guard<std::mutex> guard(state.mutex);
            Entry* target = nullptr;
            for (auto& entry : state.entries) if (entry.tag == prepared.tag) { target = &entry; break; }
            if (target && !target->removed && state.enabled.load(std::memory_order_relaxed) &&
                prepared.event.epoch == state.epoch.load(std::memory_order_relaxed) &&
                prepared.event.generation == state.generation &&
                prepared.uploadStamp == target->uploadStamp &&
                prepared.event.revision > target->highestPublished)
            {
                state.backing.invalidate(prepared.event.resource, prepared.event.epoch,
                    prepared.event.generation, prepared.uploadStamp);
                if (shareable)
                {
                    try
                    {
                        ViewerTextureBacking::Record record;
                        record.resource = prepared.event.resource; record.epoch = prepared.event.epoch;
                        record.generation = prepared.event.generation; record.uploadStamp = prepared.uploadStamp;
                        record.discard = prepared.event.discard; record.snapshot = prepared.event.snapshot;
                        (void)state.backing.retain(std::move(record), &state.wanted);
                    }
                    catch (...) {} // Main event remains valid even without CPU retention.
                }
                if (target->pending) { state.dropPending(*target); ++state.stats.coalesced; }
                target->event = std::move(prepared.event);
                target->sequence = target->event.revision;
                target->highestPublished = target->event.revision;
                target->bytes = prepared.bytes; target->pending = true;
                --target->prepared; --state.stats.prepared; ++state.stats.queued; ++state.stats.accepted;
                prepared.reserved = false;
                accepted = true;
            }
            else ++state.stats.stale;
        }
        // Never run a reservation destructor while holding the same mutex.
        prepared.release();
        return accepted;
    }

    // One locked transaction: only the exact retained latest version can be
    // renamed into a new native revision. No caller receives an uncharged CPU
    // payload borrow, and no GPU/cache equality policy is changed.
    TextureReofferResult reofferRetained(std::uint64_t resource, std::uint64_t expectedEpoch,
        std::uint64_t expectedGeneration, std::uint64_t maximumBytes) noexcept
    {
        TextureReofferResult result;
        result.source = TextureReofferSource::RetainedCpu;
        result.backingReason = TextureBackingReason::Missing;
        if (!resource || !expectedEpoch || expectedEpoch == State::invalid)
        { result.status = TextureReofferStatus::InvalidRequest; return result; }
        auto& state = *mState;
        std::lock_guard<std::mutex> guard(state.mutex);
        const auto fail = [&](TextureReofferStatus status, TextureBackingReason reason) {
            ++state.stats.backingMisses; result.status = status; result.backingReason = reason; return result;
        };
        if (!state.enabled.load(std::memory_order_relaxed))
            return fail(TextureReofferStatus::Disabled, TextureBackingReason::Disabled);
        if (state.epoch.load(std::memory_order_relaxed) != expectedEpoch || state.generation != expectedGeneration)
        {
            result.backingProvenance = TextureBackingProvenance::Mismatch;
            return fail(TextureReofferStatus::StaleEpoch, TextureBackingReason::StaleEpoch);
        }
        applyBackingInfo(result, state.backing.info(resource, expectedEpoch, expectedGeneration, &state.wanted));
        const auto* retained = state.backing.find(resource);
        if (!retained) return fail(TextureReofferStatus::NeedCpuPayload, TextureBackingReason::Missing);
        if (retained->epoch != expectedEpoch || retained->generation != expectedGeneration)
        {
            result.backingProvenance = TextureBackingProvenance::Mismatch;
            return fail(TextureReofferStatus::StaleEpoch, TextureBackingReason::StaleEpoch);
        }
        Entry* target = nullptr;
        Entry* free = nullptr;
        for (auto& entry : state.entries)
        {
            if (entry.resource == resource) target = &entry;
            if (!entry.resource && !free) free = &entry;
        }
        if (target && (target->removed || target->uploadStamp != retained->uploadStamp ||
            (target->highestPublished && target->highestPublished != retained->snapshot.revision)))
        {
            result.backingProvenance = TextureBackingProvenance::Mismatch;
            return fail(TextureReofferStatus::NeedCpuPayload, TextureBackingReason::Missing);
        }
        if (target && (target->prepared || target->uploading || target->pending))
            return fail(TextureReofferStatus::BusyProducer, TextureBackingReason::BusyProducer);
        const auto& mip = retained->snapshot.mips[0];
        const auto size = static_cast<std::uint64_t>(mip.bytes.size());
        result.width = mip.width; result.height = mip.height; result.components = 4;
        result.rawDiscard = static_cast<int>(retained->discard);
        if (size > maximumBytes)
            return fail(TextureReofferStatus::InboxBudget, TextureBackingReason::FrameBudget);
        while (state.isWanted(resource) && (state.jobs == state.limits.maxJobs ||
            size > state.limits.maxBytes - state.stats.bytes) && state.dropLowPriorityPending(resource)) {}
        if (state.jobs == state.limits.maxJobs || size > state.limits.maxBytes - state.stats.bytes ||
            state.nextTag == State::invalid || state.nextSequence == State::invalid)
            return fail(TextureReofferStatus::InboxBudget, TextureBackingReason::InboxBudget);
        if (!target)
        {
            free = nullptr;
            for (auto& entry : state.entries) if (!entry.resource) { free = &entry; break; }
            target = free;
        }
        if (!target) return fail(TextureReofferStatus::InboxBudget, TextureBackingReason::InboxBudget);
        try
        {
            // MipByteBuffer is already shared_ptr<const Storage>; these copies
            // allocate only bounded one-mip metadata, never another pixel vector.
            Event event;
            event.resource = resource; event.epoch = expectedEpoch; event.generation = expectedGeneration;
            event.revision = state.nextSequence; event.discard = retained->discard;
            event.source = ViewerTextureSource::CpuReoffer;
            event.snapshot = retained->snapshot; event.snapshot.revision = event.revision;
            ViewerTextureBacking::Record replacement = *retained;
            replacement.snapshot.revision = event.revision;
            const auto stamp = retained->uploadStamp;
            if (!target->resource) { target->resource = resource; target->tag = state.nextTag++; }
            target->uploadStamp = stamp; target->sequence = event.revision;
            target->highestPublished = event.revision; target->bytes = size;
            target->event = std::move(event); target->pending = true;
            ++state.nextSequence; ++state.jobs; ++state.stats.queued; ++state.stats.accepted;
            state.stats.bytes += size; ++state.stats.backingReplays;
            (void)state.backing.retain(std::move(replacement), &state.wanted);
            applyBackingInfo(result, state.backing.info(resource, expectedEpoch, expectedGeneration, &state.wanted));
            result.status = TextureReofferStatus::Offered; result.backingReason = TextureBackingReason::Offered;
            result.bytes = size; result.copiedBytes = 0; result.revision = target->event.revision;
            return result;
        }
        catch (...) { return fail(TextureReofferStatus::InboxBudget, TextureBackingReason::InboxBudget); }
    }

    void remove(std::uint64_t resource) noexcept
    {
        if (!resource) return;
        auto& state = *mState;
        std::lock_guard<std::mutex> guard(state.mutex);
        if (!state.enabled.load(std::memory_order_relaxed)) return;
        state.backing.invalidate(resource, state.epoch.load(std::memory_order_relaxed), state.generation, 0, false);
        (void)state.wanted.remove(resource);
        Entry* target = nullptr;
        Entry* free = nullptr;
        for (auto& entry : state.entries)
        {
            if (entry.resource == resource) target = &entry;
            if (!entry.resource && !free) free = &entry;
        }
        if (!target) target = free;
        if (!target || state.nextSequence == State::invalid || state.nextTag == State::invalid)
        { state.requestReset(); return; }
        if (target->pending) state.dropPending(*target);
        if (state.jobs == state.limits.maxJobs) { state.requestReset(); return; }
        if (!target->resource) { target->resource = resource; target->tag = state.nextTag++; }
        target->removed = true; target->pending = true;
        target->sequence = state.nextSequence++;
        target->event = {};
        target->event.kind = EventKind::Remove;
        target->event.resource = resource;
        target->event.epoch = state.epoch.load(std::memory_order_relaxed);
        target->event.generation = state.generation;
        ++state.jobs; ++state.stats.queued; ++state.stats.removed;
    }

    // Owner thread only. Removal overflow emits one bounded Reset instead of
    // silently leaving a stale GPU publication alive. Prepared old work then
    // fails its generation check; consumers retire old GPU state separately.
    bool tryPop(Event& output) noexcept
    {
        output = {};
        auto& state = *mState;
        std::lock_guard<std::mutex> guard(state.mutex);
        if (state.resetPending)
        {
            state.resetPending = false;
            output.kind = EventKind::Reset;
            output.epoch = state.epoch.load(std::memory_order_relaxed);
            output.generation = state.generation;
            return true;
        }
        Entry* first = nullptr;
        for (auto& entry : state.entries)
        {
            if (!entry.pending) continue;
            const auto priority = [&state](const Entry& value) {
                return value.event.kind != EventKind::Update ? 0 : (state.isWanted(value.resource) ? 1 : 2);
            };
            if (!first || priority(entry) < priority(*first) ||
                (priority(entry) == priority(*first) && entry.sequence < first->sequence)) first = &entry;
        }
        if (!first) return false;
        if (first->event.kind == EventKind::Update && state.isWanted(first->resource)) ++state.stats.wantedPops;
        output = std::move(first->event);
        state.stats.bytes -= first->bytes;
        --state.jobs; --state.stats.queued;
        first->bytes = 0; first->pending = false;
        if (!first->prepared && !first->uploading) *first = {};
        return true;
    }
    ViewerTextureInboxTelemetry telemetry() const noexcept
    {
        std::lock_guard<std::mutex> guard(mState->mutex);
        auto output = mState->stats;
        output.enabled = mState->enabled.load(std::memory_order_relaxed);
        return output;
    }
    ViewerTextureBackingTelemetry backingTelemetry() const noexcept
    {
        std::lock_guard<std::mutex> guard(mState->mutex);
        return mState->backing.telemetry();
    }
};
}
