// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Advisory metadata only. This owns no image, texture, queue or other resource.
#pragma once
#include "firedodo_texture_prepare_reason.h"
#include <atomic>
#include <cstdint>
#include <limits>
#include <type_traits>

namespace firedodo_native
{
enum class TextureProducerRoute : std::uint8_t { Unknown, FetchedCreateMain, FetchedCreateWorker };
enum class TextureProducerStage : std::uint8_t { Begin, Prepared, GLResult, PublishResult, Abandoned };
enum class TextureProducerAdmission : std::uint8_t
{ NotTried, UploadUnavailable, NoRaw, ExplicitFormat, PrepareRejected, Prepared };
enum class TextureProducerGlResult : std::uint8_t { NotCalled, Failed, Succeeded };
enum class TextureProducerPublication : std::uint8_t { NotTried, Rejected, Published };
enum class TextureProducerState : std::uint8_t
{ UnknownSinceInitialization, Busy, Lost, Stale, KnownLast, Exhausted };

inline const char* textureProducerRouteName(TextureProducerRoute value) noexcept
{
    switch (value)
    {
    case TextureProducerRoute::Unknown: return "Unknown";
    case TextureProducerRoute::FetchedCreateMain: return "FetchedCreateMain";
    case TextureProducerRoute::FetchedCreateWorker: return "FetchedCreateWorker";
    }
    return "Invalid";
}
inline const char* textureProducerStageName(TextureProducerStage value) noexcept
{
    switch (value)
    {
    case TextureProducerStage::Begin: return "Begin";
    case TextureProducerStage::Prepared: return "Prepared";
    case TextureProducerStage::GLResult: return "GLResult";
    case TextureProducerStage::PublishResult: return "PublishResult";
    case TextureProducerStage::Abandoned: return "Abandoned";
    }
    return "Invalid";
}
inline const char* textureProducerAdmissionName(TextureProducerAdmission value) noexcept
{
    switch (value)
    {
    case TextureProducerAdmission::NotTried: return "NotTried";
    case TextureProducerAdmission::UploadUnavailable: return "UploadUnavailable";
    case TextureProducerAdmission::NoRaw: return "NoRaw";
    case TextureProducerAdmission::ExplicitFormat: return "ExplicitFormat";
    case TextureProducerAdmission::PrepareRejected: return "PrepareRejected";
    case TextureProducerAdmission::Prepared: return "Prepared";
    }
    return "Invalid";
}
inline const char* textureProducerGlResultName(TextureProducerGlResult value) noexcept
{
    switch (value)
    {
    case TextureProducerGlResult::NotCalled: return "NotCalled";
    case TextureProducerGlResult::Failed: return "Failed";
    case TextureProducerGlResult::Succeeded: return "Succeeded";
    }
    return "Invalid";
}
inline const char* textureProducerPublicationName(TextureProducerPublication value) noexcept
{
    switch (value)
    {
    case TextureProducerPublication::NotTried: return "NotTried";
    case TextureProducerPublication::Rejected: return "Rejected";
    case TextureProducerPublication::Published: return "Published";
    }
    return "Invalid";
}
inline const char* textureProducerStateName(TextureProducerState value) noexcept
{
    switch (value)
    {
    case TextureProducerState::UnknownSinceInitialization: return "UnknownSinceInitialization";
    case TextureProducerState::Busy: return "Busy";
    case TextureProducerState::Lost: return "Lost";
    case TextureProducerState::Stale: return "Stale";
    case TextureProducerState::KnownLast: return "KnownLast";
    case TextureProducerState::Exhausted: return "Exhausted";
    }
    return "Invalid";
}

struct TextureProducerEvent
{
    std::uint64_t resource = 0, epoch = 0, generation = 0, uploadStamp = 0, revision = 0;
    TextureProducerRoute route = TextureProducerRoute::Unknown;
    TextureProducerStage stage = TextureProducerStage::Begin;
    TextureProducerAdmission admission = TextureProducerAdmission::NotTried;
    TextureProducerGlResult glResult = TextureProducerGlResult::NotCalled;
    TextureProducerPublication publication = TextureProducerPublication::NotTried;
    TexturePrepareRawReason prepareReason = TexturePrepareRawReason::NotObserved;
};

struct TextureProducerSnapshot
{
    TextureProducerState state = TextureProducerState::UnknownSinceInitialization;
    std::uint64_t serial = 0, issued = 0, dropped = 0;
    bool lossHistory = false;
    TextureProducerEvent event;
};
static_assert(std::is_trivially_copyable<TextureProducerEvent>::value, "Producer event must remain plain metadata");
static_assert(std::is_trivially_copyable<TextureProducerSnapshot>::value, "Producer snapshot must remain plain metadata");

struct TextureProducerDiagnosticTestAccess;

class TextureProducerDiagnostic
{
    friend struct TextureProducerDiagnosticTestAccess;
    // Every access to the ordinary event/recorded fields holds this same gate.
    // The reader is also a one-shot try-acquire; no plain-data seqlock is used.
    mutable std::atomic_flag mGate = ATOMIC_FLAG_INIT;
    std::atomic<std::uint64_t> mIssued{0}, mDropped{0};
    std::atomic<bool> mUnsequencedLoss{false}, mExhausted{false};
    std::uint64_t mRecorded = 0;
    TextureProducerEvent mEvent;
    static constexpr auto invalid = (std::numeric_limits<std::uint64_t>::max)();

    void drop() noexcept
    {
        auto before = mDropped.load(std::memory_order_acquire);
        if (before == invalid) { mExhausted.store(true, std::memory_order_release); return; }
        // One strong CAS only. A collision makes the count a lower bound and
        // latches Lost permanently; it can never falsely certify currentness.
        if (!mDropped.compare_exchange_strong(before, before + 1,
                std::memory_order_acq_rel, std::memory_order_acquire))
            mUnsequencedLoss.store(true, std::memory_order_release);
    }

    std::uint64_t issue(std::uint64_t before) noexcept
    {
        if (before == invalid) { mExhausted.store(true, std::memory_order_release); return 0; }
        // One strong CAS only: failure is explicit unsequenced loss, no retry.
        if (!mIssued.compare_exchange_strong(before, before + 1,
                std::memory_order_acq_rel, std::memory_order_acquire))
        {
            mUnsequencedLoss.store(true, std::memory_order_release);
            drop();
            return 0;
        }
        const auto serial = before + 1;
        if (serial == invalid)
        {
            mExhausted.store(true, std::memory_order_release);
            drop();
            return 0;
        }
        return serial;
    }

public:
    TextureProducerDiagnostic() noexcept = default;
    TextureProducerDiagnostic(const TextureProducerDiagnostic&) = delete;
    TextureProducerDiagnostic& operator=(const TextureProducerDiagnostic&) = delete;

    // A full event is supplied by the actual producer owner. True means only
    // that the metadata was copied; it must never gate rendering or publication.
    bool observe(const TextureProducerEvent& event) noexcept
    {
        if (mExhausted.load(std::memory_order_acquire)) return false;
        // Main/worker producer ownership normally serializes issuance. An
        // unexpected allocation collision is not retried or silently ignored.
        const auto serial = issue(mIssued.load(std::memory_order_acquire));
        if (!serial) return false;
        // Issuance precedes the write-gate attempt, including a skipped write.
        if (mGate.test_and_set(std::memory_order_acquire)) { drop(); return false; }
        bool copied = false;
        if (!mExhausted.load(std::memory_order_acquire) && serial > mRecorded)
        {
            mEvent = event;
            mRecorded = serial;
            copied = true;
        }
        mGate.clear(std::memory_order_release);
        if (!copied) drop(); // A delayed older writer cannot replace a newer event.
        return copied;
    }

    TextureProducerSnapshot snapshot(std::uint64_t expectedResource,
        std::uint64_t expectedEpoch, std::uint64_t expectedGeneration) const noexcept
    {
        TextureProducerSnapshot out;
        out.issued = mIssued.load(std::memory_order_acquire);
        out.dropped = mDropped.load(std::memory_order_acquire);
        if (mGate.test_and_set(std::memory_order_acquire))
        {
            out.lossHistory = out.dropped != 0 || mUnsequencedLoss.load(std::memory_order_acquire);
            out.state = mExhausted.load(std::memory_order_acquire) ?
                TextureProducerState::Exhausted : TextureProducerState::Busy;
            return out; // No ordinary shared field was read.
        }
        out.serial = mRecorded;
        out.event = mEvent;
        mGate.clear(std::memory_order_release);
        const auto issuedAfter = mIssued.load(std::memory_order_acquire);
        out.dropped = mDropped.load(std::memory_order_acquire);
        const bool unsequenced = mUnsequencedLoss.load(std::memory_order_acquire);
        out.lossHistory = out.dropped != 0 || unsequenced;
        if (mExhausted.load(std::memory_order_acquire)) out.state = TextureProducerState::Exhausted;
        else if (unsequenced || out.issued != issuedAfter || out.serial != issuedAfter)
            out.state = TextureProducerState::Lost;
        else if (!out.serial) out.state = TextureProducerState::UnknownSinceInitialization;
        else if (!expectedResource || !expectedEpoch || !expectedGeneration ||
                 out.event.resource != expectedResource || out.event.epoch != expectedEpoch ||
                 out.event.generation != expectedGeneration) out.state = TextureProducerState::Stale;
        else out.state = TextureProducerState::KnownLast;
        out.issued = issuedAfter;
        return out;
    }
};

// This temporary borrow never outlives the producer's already-owned texture.
// No lock is held between these calls, or across inbox/raw/GL operations.
class TextureProducerScope
{
    TextureProducerDiagnostic& mLedger;
    TextureProducerEvent mLatest;
    bool mFinished = false;
public:
    TextureProducerScope(TextureProducerDiagnostic& ledger, TextureProducerEvent event) noexcept
        : mLedger(ledger), mLatest(event)
    {
        mLatest.stage = TextureProducerStage::Begin;
        (void)mLedger.observe(mLatest);
    }
    TextureProducerScope(const TextureProducerScope&) = delete;
    TextureProducerScope& operator=(const TextureProducerScope&) = delete;
    ~TextureProducerScope() noexcept
    {
        if (!mFinished)
        {
            mLatest.stage = TextureProducerStage::Abandoned;
            (void)mLedger.observe(mLatest);
        }
    }
    bool observe(TextureProducerEvent event) noexcept
    {
        if (mFinished) return false;
        mLatest = event;
        return mLedger.observe(mLatest);
    }
    bool finish(TextureProducerEvent event) noexcept
    {
        if (mFinished) return false;
        mLatest = event; mFinished = true;
        return mLedger.observe(mLatest);
    }
};
}
