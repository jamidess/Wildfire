// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Exact published COPY source, minted only by its logical cache. A neutral pin
// protects lifetime; only promote() can grant exclusive GPU read permission.
// Cache/queue outlive this packet and every adopting finalizer job. Destruction
// performs NO queries/cancellation: forgotten pins retain the queue's State.
#pragma once
#include "firedodo_native_copy_queue.h"
#include <utility>

namespace firedodo_native
{
class NativeCopyTextureCache;
class NativeTextureFinalizer;

class NativePublishedCopySource
{
    friend class NativeCopyTextureCache;
    friend class NativeTextureFinalizer;
    using LogicalCheck = HRESULT (*)(void*, std::uint64_t, std::uint64_t, std::uint64_t) noexcept;
    NativeCopyQueue* mQueue = nullptr;
    NativeCopyTexturePin mPin{};
    NativeCopyTextureView mView{};
    SkyTextureSnapshot mSnapshot;
    void* mContext = nullptr;
    LogicalCheck mLogicalCheck = nullptr;
    std::uint64_t mEpoch = 0, mGeneration = 0;
    bool mPromoted = false;

    void moveFrom(NativePublishedCopySource&& other) noexcept
    {
        mQueue = std::exchange(other.mQueue, nullptr);
        mPin = std::exchange(other.mPin, {}); mView = std::exchange(other.mView, {});
        mSnapshot = std::move(other.mSnapshot);
        mContext = std::exchange(other.mContext, nullptr);
        mLogicalCheck = std::exchange(other.mLogicalCheck, nullptr);
        mEpoch = std::exchange(other.mEpoch, 0); mGeneration = std::exchange(other.mGeneration, 0);
        mPromoted = std::exchange(other.mPromoted, false);
    }
public:
    NativePublishedCopySource() = default;
    NativePublishedCopySource(const NativePublishedCopySource&) = delete;
    NativePublishedCopySource& operator=(const NativePublishedCopySource&) = delete;
    ~NativePublishedCopySource() = default; // Deliberately no GPU/owner calls.
    NativePublishedCopySource(NativePublishedCopySource&& other) noexcept { moveFrom(std::move(other)); }
    NativePublishedCopySource& operator=(NativePublishedCopySource&& other) noexcept
    {
        // Normal moves require an empty/explicitly resolved destination. Never
        // lose an unresolved pin/read on accidental replacement.
        if (this != &other && !mPin.valid() && !mPromoted) moveFrom(std::move(other));
        return *this;
    }
    bool created() const noexcept { return mQueue != nullptr; }
    bool valid() const noexcept { return mQueue && mPin.valid() && !mPromoted; }
    const SkyTextureSnapshot& snapshot() const noexcept { return mSnapshot; }
    const NativeCopyTextureTicket& physicalTicket() const noexcept { return mView.ticket; }
    const NativeCopyTextureView& physicalView() const noexcept { return mView; }
    NativeCopyQueue* queue() const noexcept { return mQueue; }
    HRESULT validateLogical() const noexcept
    {
        return mQueue && mContext && mLogicalCheck ?
            mLogicalCheck(mContext, mSnapshot.resource, mEpoch, mGeneration) : E_UNEXPECTED;
    }
    HRESULT promote(NativeCopyConsumerLease& read, NativeCopyTextureView& view) noexcept
    {
        read = {}; view = {};
        if (!mQueue || !mPin.valid() || mPromoted) return E_UNEXPECTED;
        const HRESULT valid = validateLogical();
        if (valid != S_OK) return valid;
        const HRESULT hr = mQueue->promotePinToExclusiveRead(mPin, read, view);
        if (hr == S_OK) mPromoted = true;
        return hr;
    }
    // CPU acknowledgement ONLY, after the finalizer really cancelled its
    // unexecuted read lease or sealed every executed read on the exact queue.
    // This neither signals a fence nor proves completion or releases a hold.
    void completeRead() noexcept { mPromoted = false; }
    HRESULT cancel() noexcept
    {
        if (mPromoted) return E_UNEXPECTED; // Read lease belongs to finalizer.
        if (!mPin.valid()) return S_OK;
        if (!mQueue) return E_UNEXPECTED;
        return mQueue->cancel(mPin); // Clears pin only after proven no-Execute cancel.
    }
};
}
