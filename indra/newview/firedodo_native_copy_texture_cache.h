// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Render-owner-thread adapter between the bounded CPU inbox and NativeCopyQueue.
// Logical texture lifetimes are NOT GPU resource IDs. Fixed cache slots use
// monotonically increasing GPU generations, even when a slot changes identity.
// No old slot is reassigned until every old COPY/consumer ticket has retired.
#pragma once
#include "firedodo_native_copy_queue.h"
#include "firedodo_native_texture_finalizer.h"
#include "firedodo_native_derived_memo_policy.h"
#include "firedodo_native_memo_pressure_policy.h"
#include "firedodo_viewer_texture_inbox.h"

namespace firedodo_native
{
struct NativeCopyTextureCacheConfig
{
    std::uint32_t slotCount = 3;
    std::uint64_t uploadBytes = 32ull * 1024 * 1024;
    std::uint64_t destinationBytes = 128ull * 1024 * 1024;
    std::uint64_t cpuBytes = 32ull * 1024 * 1024;
    std::size_t maxEntries = 32, maxVersions = 64;
    std::uint64_t publishedOutputBytes = 64ull * 1024 * 1024;
    std::size_t publishedOutputCount = 17;
};
struct NativeCopyTextureCacheTelemetry
{
    NativeCopyQueueTelemetry copy;
    std::uint64_t cpuBytes = 0, acceptedUpdates = 0, publishedUpdates = 0;
    std::uint64_t coalescedUpdates = 0, rejectedUpdates = 0, staleUpdates = 0;
    std::uint64_t evictions = 0, removals = 0, backpressure = 0, oversizeUpdates = 0;
    std::uint64_t consumerAcquires = 0, consumerSeals = 0;
    std::uint64_t derivedMemoHits = 0, derivedMemoMisses = 0, derivedMemoStores = 0, derivedMemoEvictions = 0;
    std::uint64_t derivedMemoBytes = 0;
    std::size_t derivedMemoOutputs = 0;
    bool derivedMemoAvailable = false;
    bool derivedMemoBudgetTracking = false, memoPressureSampleValid = false, memoPressureActive = false;
    bool memoRetentionAllowed = true, memoTrimPending = false;
    std::uint64_t memoPressureSerial = 0, memoPressureContextUid = 0;
    double memoPressureAgeSeconds = -1;
    const char* memoPressureReason = "untracked";
    std::uint64_t memoTrimDeferred = 0, memoTrimCount = 0, memoTrimLastOwnedBytesDropped = 0;
    std::size_t memoTrimLastOutputsDropped = 0;
    std::uint64_t memoCurrentProducerBytes = 0;
    unsigned memoPressureNearSamples = 0, memoPressureHealthySamples = 0;
    std::uint64_t scheduledUploadBytes = 0;
    std::uint64_t admittedJobs = 0, admittedBytes = 0; // Actual last pump COPY admissions/footprints.
    std::size_t entries = 0, published = 0, pending = 0, retiringVersions = 0;
    std::size_t wanted = 0;
    bool active = false, closing = false, poisoned = false;
};

class NativeCopyTextureCache
{
    static constexpr std::size_t none = (std::numeric_limits<std::size_t>::max)();
    enum class Phase { Free, Pending, Published, Retiring };
    enum class Removal { None, Explicit, Reset, Evicted };
    struct Version
    {
        NativeCopyTextureTicket ticket;
        SkyTextureSnapshot snapshot;
        std::uint64_t cpuBytes = 0;
        std::size_t entry = none;
        Phase phase = Phase::Free;
        unsigned discard = 0;
        ViewerTextureSource source = ViewerTextureSource::GlUpload;
    };
    struct Entry
    {
        std::uint64_t resource = 0, highestRevision = 0, lastUse = 0;
        std::size_t published = none, pending = none;
        SkyTextureSnapshot waiting;
        std::uint64_t waitingBytes = 0;
        bool hasWaiting = false;
        Removal removal = Removal::None;
        unsigned waitingDiscard = 0;
        ViewerTextureSource waitingSource = ViewerTextureSource::GlUpload;
        bool removed() const noexcept { return removal != Removal::None; }
    };
    NativeCopyQueue mCopy;
    ViewerTextureInbox* mInbox = nullptr; // Explicitly outlives this owner.
    Microsoft::WRL::ComPtr<ID3D12Device> mDevice;
    Microsoft::WRL::ComPtr<ID3D12Fence> mConsumerFence;
    Microsoft::WRL::ComPtr<IUnknown> mConsumerQueueIdentity;
    TimelineKey mConsumerTimeline{};
    // Exactly one external-source producer/COMPUTE registration per cache
    // installation. It never consumes this cache's public producer inbox.
    std::unique_ptr<NativeTextureFinalizer> mPublishedFinalizer;
    bool mPublishedFinalizerReady = false;
    struct DerivedMemoEntry { NativeDerivedMipMemoKey key{}; NativeFinalizedTexture token; };
    std::array<DerivedMemoEntry,16> mDerivedMemo{};
    std::size_t mDerivedMemoCount = 0;
    std::uint64_t mDerivedMemoBytes = 0;
    bool mDerivedMemoAvailable = false;
    NativeMemoPressurePolicy mMemoPressure;
    bool mMemoBudgetTracking = false, mMemoRetentionAllowed = true, mMemoTrimPending = false;
    NativeCopyTextureCacheConfig mConfig;
    std::vector<Entry> mEntries;
    std::vector<Version> mVersions;
    std::vector<std::uint64_t> mGpuGenerations;
    std::uint64_t mEpoch = 0, mInboxGeneration = 0, mClock = 0, mCpuBytes = 0;
    NativeCopyTextureCacheTelemetry mStats;
    bool mCreated = false, mClosing = false;
    TextureWantedSet mWanted;
    std::uint64_t mDemandFrame = 0;
    struct DemandMiss { std::uint64_t resource = 0; TextureCopyMiss reason = TextureCopyMiss::NeedCpuPayload; };
    std::array<DemandMiss, TextureWantedSet::maxResources> mDemandMisses{};
    bool wanted(std::uint64_t resource) const noexcept
    { return mWanted.contains(resource, mEpoch, mDemandFrame); }

    static std::uint64_t bytes(const SkyTextureSnapshot& snapshot) noexcept
    {
        std::uint64_t result = 0;
        for (const auto& mip : snapshot.mips) result += mip.bytes.size();
        return result;
    }
    bool healthy() const noexcept
    { return mCreated && !mCopy.telemetry().poisoned && (!mPublishedFinalizer || SUCCEEDED(mPublishedFinalizer->failureReason())); }
    void invalidateDerivedMemo(std::uint64_t resource = 0) noexcept
    {
        for (std::size_t i = 0; i < mDerivedMemoCount; ++i)
            if (!resource || mDerivedMemo[i].key.resource == resource) { mDerivedMemoAvailable = false; break; }
        // Storage/producer registration survives active sessions; logical
        // revocation is not permission to drop the session's retention allowance.
    }
    bool derivedMemoAvailable() const noexcept
    {
        if (!mDerivedMemoAvailable || !mMemoRetentionAllowed || mMemoTrimPending || !healthy() || mClosing || !mInbox || !mInbox->enabled() ||
            mInbox->epoch() != mEpoch || mInbox->generation() != mInboxGeneration) return false;
        for (std::size_t i = 0; i < mDerivedMemoCount; ++i)
        {
            const auto& key = mDerivedMemo[i].key;
            if (mInbox->pendingStatus(key.resource,mEpoch) == TextureCopyMiss::Removed ||
                mInbox->pendingRevision(key.resource,mEpoch) > key.revision) return false;
        }
        return mDerivedMemoCount != 0;
    }
    HRESULT clearDerivedMemo() noexcept
    {
        const auto oldCount = mDerivedMemoCount;
        const auto oldBytes = mDerivedMemoBytes;
        if (mPublishedFinalizer)
        {
            const auto cleared = mPublishedFinalizer->clearMemoRetention();
            if (FAILED(cleared)) return cleared;
        }
        if (mDerivedMemoCount) ++mStats.derivedMemoEvictions;
        for (auto& entry : mDerivedMemo) { entry.token.reset(); entry.key = {}; }
        mDerivedMemoCount = 0; mDerivedMemoBytes = 0; mDerivedMemoAvailable = false;
        if (mMemoTrimPending)
        {
            mMemoTrimPending = false;
            if (oldCount) ++mStats.memoTrimCount;
            mStats.memoTrimLastOwnedBytesDropped = oldBytes;
            mStats.memoTrimLastOutputsDropped = oldCount;
        }
        return S_OK;
    }
    HRESULT currentDerivedKey(const SkyTextureSnapshot& source, NativeTextureFinalizePlan plan,
        NativeDerivedMipMemoKey& key, NativeCopyTextureTicket& ticket) noexcept
    {
        if (publishedSourceLogicalCheck(this,source.resource,mEpoch,mInboxGeneration) != S_OK ||
            mInbox->pendingRevision(source.resource,mEpoch) > source.revision) return S_FALSE;
        NativeCopyTextureView view;
        const auto ready = this->view(source.resource,source.revision,ticket,view);
        if (ready != S_OK) return ready;
        const auto index = find(source.resource);
        if (index == none || mEntries[index].published == none) return S_FALSE;
        if (!sameNativeDerivedMemoBaseBytes(source,mVersions[mEntries[index].published].snapshot)) return E_INVALIDARG;
        if (!view.texture || view.srv.Format != DXGI_FORMAT_R8G8B8A8_UNORM ||
            view.srv.ViewDimension != D3D12_SRV_DIMENSION_TEXTURE2D || view.srv.Texture2D.MipLevels != 1 ||
            view.srv.Texture2D.MostDetailedMip || view.srv.Texture2D.PlaneSlice || view.srv.Texture2D.ResourceMinLODClamp ||
            view.srv.Shader4ComponentMapping != D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING) return E_INVALIDARG;
        return makeNativeDerivedMipMemoKey(source,{ticket.owner,ticket.deviceEpoch,ticket.serial,ticket.resource,ticket.revision},
            mEpoch,mInboxGeneration,static_cast<unsigned>(plan.conversion),plan.mipMode,key) ? S_OK : E_INVALIDARG;
    }
    static HRESULT publishedSourceLogicalCheck(void* context, std::uint64_t resource,
        std::uint64_t epoch, std::uint64_t generation) noexcept
    {
        auto* cache = static_cast<NativeCopyTextureCache*>(context);
        if (!cache || !cache->mCreated || cache->mClosing || epoch != cache->mEpoch || !cache->mInbox ||
            !cache->mInbox->enabled() || cache->mInbox->epoch() != epoch ||
            cache->mInbox->generation() != generation || cache->mInboxGeneration != generation)
            return E_ABORT;
        if (cache->mCopy.telemetry().poisoned) return cache->mCopy.failureReason();
        if (cache->mInbox->pendingStatus(resource, epoch) == TextureCopyMiss::Removed) return E_ABORT;
        const auto index = cache->find(resource);
        if (index == none || cache->mEntries[index].removal == Removal::Explicit ||
            cache->mEntries[index].removal == Removal::Reset) return E_ABORT;
        return S_OK; // A normal N+1 publication does not revoke pinned N.
    }
    std::size_t find(std::uint64_t resource) const noexcept
    {
        for (std::size_t i = 0; i < mEntries.size(); ++i)
            if (mEntries[i].resource == resource) return i;
        return none;
    }
    void clearCpu(Version& version) noexcept
    {
        mCpuBytes -= version.cpuBytes;
        version.cpuBytes = 0; version.snapshot = {};
    }
    void dropWaiting(Entry& entry) noexcept
    {
        mCpuBytes -= entry.waitingBytes;
        entry.waiting = {}; entry.waitingBytes = 0; entry.hasWaiting = false;
    }
    void retireVersion(std::size_t index) noexcept
    {
        if (index == none || mVersions[index].phase == Phase::Free) return;
        auto& version = mVersions[index];
        const bool wasRetiring = version.phase == Phase::Retiring;
        const HRESULT hr = mCopy.retire(version.ticket);
        clearCpu(version);
        if (hr == S_OK || (hr == E_INVALIDARG && wasRetiring)) version = {};
        else if (hr == S_FALSE) version.phase = Phase::Retiring;
        else mCopy.poisonUncertainSubmission(hr);
    }
    void removeEntry(std::size_t index, Removal reason) noexcept
    {
        auto& entry = mEntries[index];
        if (!entry.resource) return;
        invalidateDerivedMemo(entry.resource);
        if (!entry.removed()) { if (reason == Removal::Evicted) ++mStats.evictions; else ++mStats.removals; }
        // Reset/eviction are cache policy, not destruction of the logical
        // lifetime. Never weaken an explicit removal while old tickets live.
        if (entry.removal != Removal::Explicit) entry.removal = reason;
        dropWaiting(entry);
        const auto published = entry.published, pending = entry.pending;
        entry.published = entry.pending = none;
        retireVersion(published); retireVersion(pending);
    }
    void reclaimEntries() noexcept
    {
        for (std::size_t index = 0; index < mEntries.size(); ++index)
        {
            auto& entry = mEntries[index];
            if (!entry.resource || entry.hasWaiting || entry.published != none || entry.pending != none) continue;
            bool held = false;
            for (const auto& version : mVersions)
                if (version.phase != Phase::Free && version.entry == index) { held = true; break; }
            if (!held) entry = {}; // mGpuGenerations[index] deliberately survives.
        }
    }
    bool evictOne(std::size_t protectedEntry = none) noexcept
    {
        std::size_t oldest = none;
        for (std::size_t i = 0; i < mEntries.size(); ++i)
        {
            const auto& entry = mEntries[i];
            if (i == protectedEntry || !entry.resource || entry.removed()) continue;
            if (wanted(entry.resource)) continue;
            if (oldest == none || entry.lastUse < mEntries[oldest].lastUse) oldest = i;
        }
        if (oldest == none) return false;
        removeEntry(oldest, Removal::Evicted);
        reclaimEntries();
        return true;
    }
    HRESULT sweep() noexcept
    {
        const HRESULT hr = mCopy.poll();
        if (FAILED(hr)) return hr;
        for (std::size_t i = 0; i < mVersions.size(); ++i)
        {
            auto& version = mVersions[i];
            if (version.phase == Phase::Retiring) { retireVersion(i); continue; }
            if (version.phase != Phase::Pending) continue;
            NativeCopyTextureView view;
            const HRESULT ready = mCopy.ready(version.ticket, view);
            if (ready == S_FALSE) continue;
            if (FAILED(ready)) { mCopy.poisonUncertainSubmission(ready); return ready; }
            auto& entry = mEntries[version.entry];
            if (entry.removed() || entry.pending != i) { retireVersion(i); continue; }
            const auto old = entry.published;
            entry.published = i; entry.pending = none;
            version.phase = Phase::Published;
            ++mStats.publishedUpdates;
            retireVersion(old);
        }
        reclaimEntries();
        return mCopy.failureReason();
    }
    void accept(ViewerTextureInbox::Event&& event) noexcept
    {
        if (event.epoch != mEpoch) { ++mStats.staleUpdates; return; }
        if (event.kind == ViewerTextureInbox::EventKind::Reset)
        {
            invalidateDerivedMemo();
            clearWanted();
            for (std::size_t i = 0; i < mEntries.size(); ++i) removeEntry(i, Removal::Reset);
            mInboxGeneration = event.generation; reclaimEntries(); return;
        }
        if (!mInboxGeneration) mInboxGeneration = event.generation;
        if (event.generation != mInboxGeneration) { ++mStats.staleUpdates; return; }
        auto index = find(event.resource);
        if (event.kind == ViewerTextureInbox::EventKind::Remove)
        {
            noteMiss(event.resource, TextureCopyMiss::Removed);
            (void)mWanted.remove(event.resource);
            if (index != none) removeEntry(index, Removal::Explicit);
            reclaimEntries(); return;
        }
        if (event.snapshot.validate() != SkyTextureCheck::Ready ||
            event.snapshot.resource != event.resource || event.snapshot.revision != event.revision)
        { ++mStats.rejectedUpdates; return; }
        if (index != none && (mEntries[index].removal == Removal::Explicit ||
            event.revision <= mEntries[index].highestRevision))
        { ++mStats.staleUpdates; return; }
        invalidateDerivedMemo(event.resource);
        if (index == none)
        {
            for (std::size_t i = 0; i < mEntries.size(); ++i) if (!mEntries[i].resource) { index = i; break; }
            if (index == none && evictOne())
                for (std::size_t i = 0; i < mEntries.size(); ++i) if (!mEntries[i].resource) { index = i; break; }
            if (index == none) { ++mStats.backpressure; return; }
        }
        const auto size = bytes(event.snapshot);
        if (size > mConfig.cpuBytes) { ++mStats.rejectedUpdates; return; }
        auto& entry = mEntries[index];
        if (entry.hasWaiting) { dropWaiting(entry); ++mStats.coalescedUpdates; }
        if (entry.pending != none)
        {
            retireVersion(entry.pending); entry.pending = none; ++mStats.coalescedUpdates;
        }
        while (size > mConfig.cpuBytes - mCpuBytes)
            if (!evictOne(index)) { ++mStats.backpressure; return; }
        try
        {
            for (auto& mip : event.snapshot.mips) mip.bytes.share();
            entry.resource = event.resource; entry.highestRevision = event.revision;
            // A fresh update may revive this SAME logical lifetime after a
            // Reset/eviction while its immutable old destinations retire.
            // Reassignment to a different lifetime still requires reclaimEntries.
            entry.removal = Removal::None;
            entry.lastUse = ++mClock;
            entry.waiting = std::move(event.snapshot); entry.waitingBytes = size; entry.hasWaiting = true;
            entry.waitingDiscard = event.discard; entry.waitingSource = event.source;
            mCpuBytes += size; ++mStats.acceptedUpdates;
        }
        catch (...) { ++mStats.rejectedUpdates; }
    }
    UINT64 footprintBytes(const SkyTextureSnapshot& snapshot) const noexcept
    {
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = snapshot.mips[0].width; desc.Height = snapshot.mips[0].height;
        desc.DepthOrArraySize = 1; desc.MipLevels = static_cast<UINT16>(snapshot.mips.size());
        desc.SampleDesc.Count = 1;
        desc.Format = snapshot.format == SkyTextureFormat::LinearRGBA8 ? DXGI_FORMAT_R8G8B8A8_UNORM :
            snapshot.format == SkyTextureFormat::SRGBA8 ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R32G32B32A32_FLOAT;
        UINT64 size = 0;
        mDevice->GetCopyableFootprints(&desc, 0, desc.MipLevels, 0, nullptr, nullptr, nullptr, &size);
        return size;
    }
public:
    NativeCopyTextureCache() = default;
    NativeCopyTextureCache(const NativeCopyTextureCache&) = delete;
    NativeCopyTextureCache& operator=(const NativeCopyTextureCache&) = delete;

    HRESULT create(ID3D12Device* device, ID3D12CommandQueue* directQueue, std::uint64_t epoch,
        ViewerTextureInbox& inbox, const NativeCopyTextureCacheConfig& config = {}) noexcept
    {
        if (mCreated) return E_UNEXPECTED;
        if (!device || !directQueue || directQueue->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_DIRECT ||
            !config.maxEntries || config.maxEntries > config.maxVersions || config.maxVersions > 256 ||
            !config.cpuBytes || config.publishedOutputCount < 2 || config.publishedOutputCount > 17 ||
            config.publishedOutputBytes < 4096 || config.publishedOutputBytes > 64ull * 1024 * 1024) return E_INVALIDARG;
        Microsoft::WRL::ComPtr<IUnknown> consumerIdentity;
        HRESULT hr = directQueue->QueryInterface(IID_PPV_ARGS(&consumerIdentity));
        if (FAILED(hr)) return hr;
        try
        {
            mEntries.resize(config.maxEntries); mVersions.resize(config.maxVersions);
            mGpuGenerations.resize(config.maxEntries, 0);
        }
        catch (...) { return E_OUTOFMEMORY; }
        NativeCopyQueueConfig copy;
        copy.deviceEpoch = epoch; copy.slotCount = config.slotCount;
        copy.uploadBytes = config.uploadBytes; copy.destinationBytes = config.destinationBytes;
        copy.maxVersions = config.maxVersions;
        hr = mCopy.create(device, copy);
        if (FAILED(hr)) return hr;
        hr = device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&mConsumerFence));
        if (SUCCEEDED(hr)) hr = mCopy.registerConsumerTimeline(QueueKind::Direct, directQueue, mConsumerFence.Get(), mConsumerTimeline);
        if (FAILED(hr)) { (void)mCopy.closeNonBlocking(); mConsumerFence.Reset(); return hr; }
        mDevice = device; mInbox = &inbox; mEpoch = epoch; mConfig = config;
        mConsumerQueueIdentity = std::move(consumerIdentity);
        mInboxGeneration = mClock = mCpuBytes = 0; mStats = {};
        mDemandFrame = 0; mDemandMisses = {};
        (void)mWanted.configure(epoch, (std::min)(config.maxEntries, TextureWantedSet::maxResources));
        const LUID luid = device->GetAdapterLuid();
        mMemoPressure.configure(epoch,luid.LowPart,luid.HighPart,mCopy.copyTimeline().identity);
        mMemoBudgetTracking = false; mMemoRetentionAllowed = true; mMemoTrimPending = false;
        mCreated = true; mClosing = false; return S_OK;
    }
    NativeCopyQueue& queue() noexcept { return mCopy; }
    const NativeCopyQueue& queue() const noexcept { return mCopy; }
    HRESULT ensurePublishedFinalizer(NativeTextureFinalizer*& output) noexcept
    {
        output = nullptr;
        if (!healthy() || mClosing) return E_ABORT;
        if (mPublishedFinalizer && mPublishedFinalizerReady)
        { output = mPublishedFinalizer.get(); return S_OK; }
        if (mPublishedFinalizer)
        {
            const HRESULT closed = mPublishedFinalizer->closeNonBlocking();
            if (closed != S_OK) return FAILED(closed) ? closed : E_PENDING;
            mPublishedFinalizer.reset();
        }
        try
        {
            // Publish the wrapper before fallible initialization so a retained
            // failed producer remains reachable through explicit cache close.
            mPublishedFinalizer = std::make_unique<NativeTextureFinalizer>();
            NativeTextureFinalizerConfig config;
            config.sourceCopy.deviceEpoch = mEpoch;
            config.maxJobs = 2; config.maxLiveOutputs = mConfig.publishedOutputCount;
            config.maxOutputBytes = mConfig.publishedOutputBytes;
            const HRESULT hr = mPublishedFinalizer->createBorrowed(mDevice.Get(), mCopy, config);
            if (hr != S_OK)
            {
                const HRESULT closed = mPublishedFinalizer->closeNonBlocking();
                if (closed == S_OK) mPublishedFinalizer.reset();
                return hr;
            }
            mPublishedFinalizerReady = true; output = mPublishedFinalizer.get(); return S_OK;
        }
        catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch (...) { return E_FAIL; }
    }
    bool derivedMemoBudgetTracking() const noexcept { return mMemoBudgetTracking; }
    // Observe only CPU accounting metadata. Unknown evidence is not zero
    // headroom or healthy recovery and cannot cancel an already requested trim.
    HRESULT observeDerivedMemoBudget(const firedodo_gpu::BudgetSnapshot& sample) noexcept
    {
        const auto failure = failureReason(); if (FAILED(failure)) return failure;
        if (!mCreated || mClosing) return E_ABORT;
        if (!mMemoBudgetTracking || !mMemoPressure.observe(sample)) return S_FALSE;
        mMemoRetentionAllowed = !mMemoPressure.active();
        if (!mMemoRetentionAllowed)
        {
            mDerivedMemoAvailable = false;
            if (mDerivedMemoCount) mMemoTrimPending = true;
        }
        return S_OK;
    }
    // Explicit idle maintenance only. Never called implicitly by pump(0,0),
    // never observes a GPU fence, and never closes/cancels a source or renderer.
    HRESULT trimDerivedMemoNonBlocking() noexcept
    {
        const auto failure = failureReason(); if (FAILED(failure)) return failure;
        if (!mMemoTrimPending) return S_OK;
        if (mPublishedFinalizer && mPublishedFinalizer->borrowedSessionActive())
        { ++mStats.memoTrimDeferred; return S_FALSE; }
        return clearDerivedMemo();
    }
    // Exclusive source session must already be acquired. A packet is either a
    // complete hit or the WHOLE old packet is evicted before the first miss job.
    // This method never offers/pins/submits a source. Caller retains wrappers.
    HRESULT prepareDerivedPacket(const std::vector<SkyTextureSnapshot>& sources, NativeTextureFinalizePlan plan,
        bool allowReuse, std::uint64_t expectedWholeOutputBytes, std::vector<NativeFinalizedTexture>& hits) noexcept
    {
        const auto failure = failureReason(); if (FAILED(failure)) return failure;
        if (!healthy() || mClosing) return E_ABORT;
        if (allowReuse) mMemoBudgetTracking = true;
        if (!mPublishedFinalizer || !mPublishedFinalizerReady || !mPublishedFinalizer->borrowedSessionActive()) return E_UNEXPECTED;
        if (!plan.valid() || plan.mipMode != NativeTextureMipMode::FullChainAreaBox || sources.empty() ||
            sources.size() > mDerivedMemo.size()) return E_INVALIDARG;
        if (sources.size() > mConfig.publishedOutputCount || !expectedWholeOutputBytes ||
            expectedWholeOutputBytes > mConfig.publishedOutputBytes) return E_OUTOFMEMORY;
        std::array<NativeDerivedMipMemoKey,16> keys{};
        bool current = true;
        for (std::size_t i = 0; i < sources.size(); ++i)
        {
            if (sources[i].validate() != SkyTextureCheck::Ready || sources[i].format != SkyTextureFormat::LinearRGBA8 ||
                sources[i].mips.size() != 1) return E_INVALIDARG;
            for (std::size_t j = 0; j < i; ++j) if (sources[i].resource == sources[j].resource) return E_INVALIDARG;
            NativeCopyTextureTicket ticket;
            const auto found = currentDerivedKey(sources[i],plan,keys[i],ticket);
            if (FAILED(found)) return found;
            if (found != S_OK) current = false;
        }
        bool completeHit = allowReuse && current && derivedMemoAvailable() && sources.size() == mDerivedMemoCount;
        std::array<std::size_t,16> indices{};
        for (std::size_t i = 0; completeHit && i < sources.size(); ++i)
        {
            std::size_t index = 0;
            while (index < mDerivedMemoCount && !(keys[i] == mDerivedMemo[index].key)) ++index;
            if (index == mDerivedMemoCount) completeHit = false;
            else indices[i] = index;
        }
        if (completeHit)
        {
            if (mDerivedMemoBytes != expectedWholeOutputBytes) return E_INVALIDARG;
            try
            {
                std::vector<NativeFinalizedTexture> candidate; candidate.reserve(sources.size());
                for (std::size_t i = 0; i < sources.size(); ++i) candidate.push_back(mDerivedMemo[indices[i]].token);
                hits.swap(candidate); ++mStats.derivedMemoHits; return S_OK;
            }
            catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
            catch (...) { return E_FAIL; }
        }
        const auto cleared = clearDerivedMemo(); if (FAILED(cleared)) return cleared;
        ++mStats.derivedMemoMisses; return S_FALSE; // No partial tokens escape.
    }
    // Best-effort whole-packet publication after every opaque output is ready.
    // Exact source bytes/current keys are checked again; stale N simply skips.
    HRESULT rememberDerivedPacket(const std::vector<SkyTextureSnapshot>& sources, NativeTextureFinalizePlan plan,
        const std::vector<NativeFinalizedTexture>& tokens) noexcept
    {
        const auto failure = failureReason(); if (FAILED(failure)) return failure;
        if (!healthy() || mClosing) return S_FALSE;
        mMemoBudgetTracking = true;
        if (!mMemoRetentionAllowed || mMemoTrimPending) return S_FALSE;
        if (!mPublishedFinalizer || !mPublishedFinalizerReady || !mPublishedFinalizer->borrowedSessionActive()) return E_UNEXPECTED;
        if (!plan.valid() || plan.mipMode != NativeTextureMipMode::FullChainAreaBox || sources.empty() ||
            sources.size() != tokens.size() || sources.size() > mDerivedMemo.size()) return E_INVALIDARG;
        if (sources.size() > mConfig.publishedOutputCount) return E_OUTOFMEMORY;
        std::array<NativeDerivedMipMemoKey,16> keys{};
        std::uint64_t bytes = 0;
        for (std::size_t i = 0; i < sources.size(); ++i)
        {
            if (sources[i].validate() != SkyTextureCheck::Ready || sources[i].format != SkyTextureFormat::LinearRGBA8 ||
                sources[i].mips.size() != 1) return E_INVALIDARG;
            for (std::size_t j = 0; j < i; ++j) if (sources[i].resource == sources[j].resource) return E_INVALIDARG;
            NativeCopyTextureTicket ticket;
            const auto current = currentDerivedKey(sources[i],plan,keys[i],ticket);
            if (current != S_OK) return current;
            const auto& token = tokens[i]; const auto& info = token.info(); NativeTextureMipLayout layout;
            if (!token.valid() || !makeNativeTextureMipLayout(keys[i].width,keys[i].height,plan.mipMode,layout) ||
                info.resource != sources[i].resource || info.revision != sources[i].revision ||
                info.sourceResource != sources[i].resource || info.sourceRevision != sources[i].revision ||
                info.deviceEpoch != mEpoch || info.conversion != plan.conversion || info.mipMode != plan.mipMode ||
                info.format != SkyTextureFormat::LinearRGBA32F || info.role != sources[i].role ||
                info.wrapU != sources[i].u || info.wrapV != sources[i].v || info.filter != sources[i].filter ||
                info.width != keys[i].width || info.height != keys[i].height || info.mipLevels != layout.count ||
                !mPublishedFinalizer->matchesMemoSource(token,keys[i])) return E_INVALIDARG;
            if (info.allocationBytes > mConfig.publishedOutputBytes - bytes) return E_OUTOFMEMORY;
            bytes += info.allocationBytes;
        }
        const auto retained = mPublishedFinalizer->replaceMemoRetention(tokens);
        if (retained != S_OK) return retained;
        // Fixed metadata/opaque ownership assignment cannot allocate or fail.
        for (std::size_t i = 0; i < sources.size(); ++i) { mDerivedMemo[i].key = keys[i]; mDerivedMemo[i].token = tokens[i]; }
        for (std::size_t i = sources.size(); i < mDerivedMemo.size(); ++i) { mDerivedMemo[i].key = {}; mDerivedMemo[i].token.reset(); }
        mDerivedMemoCount = sources.size(); mDerivedMemoBytes = bytes; mDerivedMemoAvailable = true;
        ++mStats.derivedMemoStores; return S_OK;
    }
    HRESULT pinPublishedSource(const SkyTextureSnapshot& source, NativePublishedCopySource& output) noexcept
    {
        // Resolved metadata may be reused, but never replace a live pin/read.
        if (output.mPin.valid() || output.mPromoted) return E_INVALIDARG;
        if (!healthy() || mClosing) return E_ABORT;
        if (!mPublishedFinalizer || !mPublishedFinalizerReady || !mPublishedFinalizer->borrowedSessionActive() ||
            mPublishedFinalizer->borrowedCopyOwner() != &mCopy) return E_UNEXPECTED;
        if (source.validate() != SkyTextureCheck::Ready || source.format != SkyTextureFormat::LinearRGBA8 ||
            source.mips.size() != 1) return E_INVALIDARG;
        try
        {
            NativeCopyTextureTicket ticket; NativeCopyTextureView view;
            const HRESULT ready = this->view(source.resource, source.revision, ticket, view);
            if (ready != S_OK) return ready;
            const auto index = find(source.resource);
            if (index == none || mEntries[index].published == none) return S_FALSE;
            const auto& original = mVersions[mEntries[index].published].snapshot;
            if (original.resource != source.resource || original.revision != source.revision ||
                original.format != source.format || original.mips.size() != 1 ||
                original.mips[0].width != source.mips[0].width || original.mips[0].height != source.mips[0].height ||
                original.mips[0].bytes.size() != source.mips[0].bytes.size() ||
                std::memcmp(original.mips[0].bytes.data(), source.mips[0].bytes.data(), source.mips[0].bytes.size()))
                return E_INVALIDARG;
            // Captured wrap/filter/role are intentionally allowed to differ;
            // the logical exact version and base image bytes must match.
            if (!view.texture || view.srv.Format != DXGI_FORMAT_R8G8B8A8_UNORM ||
                view.srv.ViewDimension != D3D12_SRV_DIMENSION_TEXTURE2D ||
                view.srv.Shader4ComponentMapping != D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING ||
                view.srv.Texture2D.MostDetailedMip != 0 || view.srv.Texture2D.MipLevels != 1 ||
                view.srv.Texture2D.PlaneSlice != 0 || view.srv.Texture2D.ResourceMinLODClamp != 0)
                return E_INVALIDARG;
            NativePublishedCopySource candidate;
            candidate.mSnapshot = source; shareSkyTextureMips(candidate.mSnapshot);
            candidate.mQueue = &mCopy; candidate.mContext = this;
            candidate.mLogicalCheck = &NativeCopyTextureCache::publishedSourceLogicalCheck;
            candidate.mEpoch = mEpoch; candidate.mGeneration = mInboxGeneration;
            // Every allocation precedes the fixed-slot pin. No lookup/rebind to
            // a later public revision can happen after this admission.
            const HRESULT pinned = mCopy.pin(ticket, mPublishedFinalizer->sourceConsumerTimeline(), candidate.mPin, candidate.mView);
            if (pinned != S_OK) return pinned;
            output = std::move(candidate); return S_OK;
        }
        catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch (...) { return E_FAIL; }
    }
    // Logical invalidation only: an already held N remains valid when N+1
    // publishes. Remove/Reset is still observed after its inbox event was popped.
    bool retainedResourceValid(std::uint64_t resource,std::uint64_t epoch) const noexcept
    {
        if(!healthy() || mClosing || epoch!=mEpoch || !resource) return false;
        const auto index=find(resource);
        return index!=none && mEntries[index].removal!=Removal::Explicit &&
            mEntries[index].removal!=Removal::Reset;
    }
    TimelineKey consumerKey() const noexcept { return mConsumerTimeline; }
    bool matchesConsumerQueue(ID3D12CommandQueue* queue) const noexcept
    {
        if (!healthy() || mClosing || !queue || !mConsumerQueueIdentity) return false;
        Microsoft::WRL::ComPtr<IUnknown> identity;
        return SUCCEEDED(queue->QueryInterface(IID_PPV_ARGS(&identity))) &&
            identity.Get() == mConsumerQueueIdentity.Get();
    }
    TextureCopyMiss setWanted(std::uint64_t owner, std::uint64_t epoch, std::uint64_t frame,
        std::uint64_t deadline, const std::uint64_t* resources, std::size_t count) noexcept
    {
        if (!mCreated) return TextureCopyMiss::Disabled;
        if (mClosing) return TextureCopyMiss::Closing;
        if (!healthy()) return TextureCopyMiss::Poisoned;
        auto next = mWanted;
        const auto previousOwner = mWanted.owner(mEpoch, frame);
        const auto result = next.replace(owner, epoch, frame, deadline, resources, count);
        if (result != TextureCopyMiss::Ready) return result;
        if (!mInbox) return TextureCopyMiss::Disabled;
        const auto admitted = mInbox->setWanted(owner, epoch, frame, deadline, resources, count);
        if (admitted != TextureCopyMiss::Ready) return admitted;
        mWanted = next; mDemandFrame = frame;
        if (previousOwner != owner) mDemandMisses = {};
        for (auto& miss : mDemandMisses) if (!wanted(miss.resource)) miss = {};
        return TextureCopyMiss::Ready;
    }
    void advanceWanted(std::uint64_t frame) noexcept
    {
        if (mWanted.advance(mEpoch, frame) == TextureCopyMiss::Ready) mDemandFrame = frame;
        if (!mWanted.owner(mEpoch, mDemandFrame)) mDemandMisses = {};
        if (mInbox) mInbox->advanceWanted(mEpoch, frame);
    }
    void clearWanted(std::uint64_t owner = 0) noexcept
    {
        const auto old = mWanted.owner(mEpoch, mDemandFrame);
        mWanted.clear(owner);
        if (!owner || owner == old) mDemandMisses = {};
        if (mInbox) mInbox->clearWanted(owner);
    }
    void noteMiss(std::uint64_t resource, TextureCopyMiss reason) noexcept
    {
        if (!wanted(resource)) return;
        // Busy/budget/source availability is retried, never negatively cached.
        if (reason != TextureCopyMiss::Removed)
        {
            for (auto& miss : mDemandMisses) if (miss.resource == resource) miss = {};
            return;
        }
        DemandMiss* free = nullptr;
        for (auto& miss : mDemandMisses)
        {
            if (miss.resource == resource) { miss.reason = reason; return; }
            if (!miss.resource && !free) free = &miss;
        }
        if (free) *free = {resource, reason};
    }
    NativeCopyTextureLookup lookup(std::uint64_t resource, std::uint64_t epoch,
        SkyTextureSnapshot& output, std::uint64_t revision = 0) noexcept
    {
        output = {};
        NativeCopyTextureLookup result; result.resource = resource; result.epoch = mEpoch;
        result.wanted = wanted(resource);
        const auto fail = [&result](TextureCopyMiss reason) { result.reason = reason; return result; };
        if (!resource || resource == TextureWantedSet::invalid) return fail(TextureCopyMiss::InvalidRequest);
        if (!mCreated) return fail(TextureCopyMiss::Disabled);
        if (epoch != mEpoch) return fail(TextureCopyMiss::StaleEpoch);
        if (mClosing) return fail(TextureCopyMiss::Closing);
        if (!healthy()) return fail(TextureCopyMiss::Poisoned);
        if (!mInbox || !mInbox->enabled()) return fail(TextureCopyMiss::Disabled);
        if (mInbox->epoch() != mEpoch || (mInboxGeneration && mInbox->generation() != mInboxGeneration))
            return fail(TextureCopyMiss::StaleEpoch);
        const auto inboxStatus = mInbox->pendingStatus(resource, epoch);
        if (inboxStatus == TextureCopyMiss::Removed) return fail(inboxStatus);
        const auto queuedRevision = mInbox->pendingRevision(resource, epoch);
        result.pendingRevision = queuedRevision;
        const auto index = find(resource);
        if (index != none)
        {
            auto& entry = mEntries[index];
            if (entry.removal == Removal::Explicit) return fail(TextureCopyMiss::Removed);
            if (!result.pendingRevision && entry.pending != none) result.pendingRevision = mVersions[entry.pending].snapshot.revision;
            else if (!result.pendingRevision && entry.hasWaiting) result.pendingRevision = entry.waiting.revision;
            if (!entry.removed() && entry.published != none)
            {
                const auto& version = mVersions[entry.published];
                result.publishedRevision = version.snapshot.revision;
                result.rawDiscard = version.discard; result.source = version.source;
                if (!revision || version.snapshot.revision == revision)
                {
                    try { output = version.snapshot; }
                    catch (...) { return fail(TextureCopyMiss::Capacity); }
                    entry.lastUse = ++mClock;
                    return fail(TextureCopyMiss::Ready);
                }
            }
            if (revision && result.pendingRevision != revision) return fail(TextureCopyMiss::RevisionMismatch);
            if (queuedRevision && (!revision || queuedRevision == revision))
                return fail(TextureCopyMiss::PendingAdmission);
            if (entry.pending != none) return fail(TextureCopyMiss::PendingCopy);
            if (entry.hasWaiting) return fail(TextureCopyMiss::PendingAdmission);
        }
        if (revision && result.pendingRevision && result.pendingRevision != revision)
            return fail(TextureCopyMiss::RevisionMismatch);
        if (inboxStatus != TextureCopyMiss::NeedCpuPayload) return fail(inboxStatus);
        if (mWanted.owner(mEpoch, mDemandFrame))
            for (const auto& miss : mDemandMisses) if (miss.resource == resource) return fail(miss.reason);
        return fail(TextureCopyMiss::NeedCpuPayload);
    }

    // Poll-only is explicit: no event pop, admission or eviction at (0,0).
    HRESULT pump(unsigned maximumJobs, std::uint64_t maximumBytes) noexcept
    {
        mStats.admittedJobs = mStats.admittedBytes = 0;
        if (!mCreated || mClosing) return E_UNEXPECTED;
        HRESULT hr = sweep();
        if (FAILED(hr) || !maximumJobs || !maximumBytes) return hr;
        if (!mInbox || !mInbox->enabled() || mInbox->epoch() != mEpoch) return S_FALSE;
        ViewerTextureInbox::Event event;
        for (unsigned count = 0; count < maximumJobs && mInbox->tryPop(event); ++count) accept(std::move(event));
        unsigned scheduled = 0;
        std::uint64_t scheduledBytes = 0;
        for (unsigned priority = 0; priority < 2 && scheduled < maximumJobs; ++priority)
        for (std::size_t index = 0; index < mEntries.size() && scheduled < maximumJobs; ++index)
        {
            auto& entry = mEntries[index];
            if (!entry.resource || entry.removed() || !entry.hasWaiting || entry.pending != none) continue;
            if ((priority == 0) != wanted(entry.resource)) continue;
            const auto upload = footprintBytes(entry.waiting);
            if (!upload || upload == completionInvalidValue) { mCopy.poisonUncertainSubmission(); return E_FAIL; }
            // A larger one-job footprint cannot ever fit this caller's whole
            // per-frame allowance (or a COPY partition). Explicitly reject it;
            // keep the older published version instead of retaining a dead job.
            if (upload > maximumBytes || upload > mCopy.telemetry().uploadSlotCapacityBytes)
            { ++mStats.oversizeUpdates; ++mStats.rejectedUpdates; dropWaiting(entry); continue; }
            if (upload > maximumBytes - scheduledBytes) continue;
            const auto capacity = mCopy.telemetry();
            if (capacity.queuedJobs + capacity.inFlightCopies >= mConfig.slotCount)
            { ++mStats.backpressure; continue; } // Eviction cannot free COPY staging.
            std::size_t versionIndex = none;
            for (std::size_t i = 0; i < mVersions.size(); ++i)
                if (mVersions[i].phase == Phase::Free) { versionIndex = i; break; }
            if (versionIndex == none) { (void)evictOne(index); ++mStats.backpressure; continue; }
            if (mGpuGenerations[index] == completionInvalidValue - 1) return E_FAIL;
            // Immutable bytes are shared for this transient renamed snapshot;
            // no logical identity/revision is exposed as a GPU ticket identity.
            SkyTextureSnapshot uploadSnapshot;
            try { uploadSnapshot = entry.waiting; }
            catch (...) { return E_OUTOFMEMORY; }
            uploadSnapshot.resource = static_cast<std::uint64_t>(index) + 1;
            uploadSnapshot.revision = ++mGpuGenerations[index];
            NativeCopyTextureTicket ticket;
            hr = mCopy.enqueueTexture(uploadSnapshot, ticket);
            if (hr == S_FALSE)
            {
                const auto pressure = mCopy.telemetry();
                if (pressure.queuedJobs + pressure.inFlightCopies < mConfig.slotCount)
                    (void)evictOne(index);
                ++mStats.backpressure; continue;
            }
            if (FAILED(hr))
            {
                if (mCopy.telemetry().poisoned) return hr;
                ++mStats.rejectedUpdates; dropWaiting(entry); continue;
            }
            auto& version = mVersions[versionIndex];
            version.ticket = ticket; version.entry = index; version.phase = Phase::Pending;
            version.discard = entry.waitingDiscard; version.source = entry.waitingSource;
            version.snapshot = std::move(entry.waiting); version.cpuBytes = entry.waitingBytes;
            entry.waitingBytes = 0; entry.hasWaiting = false; entry.pending = versionIndex;
            scheduledBytes += upload; ++scheduled;
        }
        mStats.scheduledUploadBytes += scheduledBytes;
        mStats.admittedJobs = scheduled; mStats.admittedBytes = scheduledBytes;
        hr = mCopy.submitPending(maximumJobs);
        if (FAILED(hr)) return hr;
        reclaimEntries();
        return scheduled ? S_OK : S_FALSE;
    }

    bool published(std::uint64_t resource, SkyTextureSnapshot& output) noexcept
    {
        return lookup(resource, mEpoch, output).reason == TextureCopyMiss::Ready;
    }
    HRESULT view(std::uint64_t resource, std::uint64_t revision, NativeCopyTextureTicket& ticket,
        NativeCopyTextureView& output) noexcept
    {
        ticket = {}; output = {};
        if (!healthy() || mClosing) return E_UNEXPECTED;
        if (!mInbox || !mInbox->enabled() || mInbox->epoch() != mEpoch) return S_FALSE;
        if ((mInboxGeneration && mInbox->generation() != mInboxGeneration) ||
            mInbox->pendingStatus(resource, mEpoch) == TextureCopyMiss::Removed) return S_FALSE;
        const auto index = find(resource);
        if (index == none || mEntries[index].removed() || mEntries[index].published == none) return S_FALSE;
        const auto& version = mVersions[mEntries[index].published];
        if (version.snapshot.revision != revision) return S_FALSE;
        const HRESULT hr = mCopy.ready(version.ticket, output);
        if (hr == S_OK) { ticket = version.ticket; mEntries[index].lastUse = ++mClock; }
        return hr;
    }
    HRESULT acquire(std::uint64_t resource, std::uint64_t revision, NativeCopyConsumerLease& lease,
        NativeCopyTextureView& output) noexcept
    {
        lease = {}; output = {};
        NativeCopyTextureTicket ticket;
        const HRESULT hr = view(resource, revision, ticket, output);
        if (hr != S_OK) return hr;
        const HRESULT acquired = mCopy.acquire(ticket, consumerKey(), lease, output);
        if (acquired == S_OK) ++mStats.consumerAcquires;
        return acquired;
    }
    HRESULT cancel(NativeCopyConsumerLease lease) noexcept { return mCopy.cancel(lease); }
    HRESULT seal(NativeCopyConsumerLease lease, CompletionPoint& signal) noexcept
    {
        const HRESULT hr = mCopy.seal(lease, signal);
        if (hr == S_OK) ++mStats.consumerSeals;
        return hr;
    }
    HRESULT failureReason() const noexcept
    {
        const auto source = mCopy.failureReason();
        return FAILED(source) ? source : (mPublishedFinalizer ? mPublishedFinalizer->failureReason() : S_OK);
    }
    void poisonUncertainSubmission(HRESULT reason = E_FAIL) noexcept { mCopy.poisonUncertainSubmission(reason); }
    HRESULT closeNonBlocking() noexcept
    {
        if (!mCreated) return S_OK;
        mClosing = true;
        clearWanted();
        for (std::size_t i = 0; i < mEntries.size(); ++i) removeEntry(i, Removal::Explicit);
        // Do not latch the public COPY owner closed while a child session still
        // needs to cancel/observe its source reads. Keep the producer wrapper
        // alive until COPY close succeeds, including repeated S_FALSE calls.
        if (mPublishedFinalizer)
        {
            if (!mPublishedFinalizer->borrowedSessionActive())
            {
                const auto cleared = clearDerivedMemo();
                if (cleared != S_OK) return cleared;
            }
            const HRESULT producer = mPublishedFinalizer->closeNonBlocking();
            if (producer != S_OK) return producer;
            mPublishedFinalizerReady = false;
        }
        const HRESULT hr = mCopy.closeNonBlocking();
        if (hr != S_OK) return hr;
        mPublishedFinalizer.reset();
        mVersions.clear(); mEntries.clear(); mGpuGenerations.clear(); mCpuBytes = 0;
        mConsumerFence.Reset(); mConsumerQueueIdentity.Reset(); mDevice.Reset(); mInbox = nullptr;
        mMemoBudgetTracking = false; mMemoRetentionAllowed = true; mMemoTrimPending = false;
        mMemoPressure = NativeMemoPressurePolicy{};
        mCreated = false; return S_OK;
    }
    NativeCopyTextureCacheTelemetry telemetry() const noexcept
    {
        auto output = mStats; output.copy = mCopy.telemetry(); output.cpuBytes = mCpuBytes;
        output.derivedMemoOutputs = mDerivedMemoCount; output.derivedMemoBytes = mDerivedMemoBytes;
        output.derivedMemoAvailable = derivedMemoAvailable();
        output.derivedMemoBudgetTracking = mMemoBudgetTracking;
        output.memoPressureSampleValid = mMemoPressure.sampleValid(); output.memoPressureActive = mMemoPressure.active();
        output.memoRetentionAllowed = mMemoRetentionAllowed; output.memoTrimPending = mMemoTrimPending;
        output.memoPressureSerial = mMemoPressure.serial(); output.memoPressureContextUid = mMemoPressure.contextUid();
        output.memoPressureAgeSeconds = mMemoPressure.ageSeconds();
        output.memoPressureReason = mMemoBudgetTracking ? mMemoPressure.reason() : "untracked";
        output.memoPressureNearSamples = mMemoPressure.decision().nearSamples;
        output.memoPressureHealthySamples = mMemoPressure.decision().healthySamples;
        output.memoCurrentProducerBytes = mPublishedFinalizer ? mPublishedFinalizer->telemetry().outputBytes : 0;
        output.active = healthy() && !mClosing; output.closing = mClosing;
        output.poisoned = output.copy.poisoned || FAILED(failureReason());
        output.wanted = mWanted.size(mEpoch, mDemandFrame);
        for (const auto& entry : mEntries)
        {
            if (!entry.resource) continue;
            ++output.entries;
            if (entry.published != none) ++output.published;
            if (entry.pending != none || entry.hasWaiting) ++output.pending;
        }
        for (const auto& version : mVersions) if (version.phase == Phase::Retiring) ++output.retiringVersions;
        return output;
    }
};
}
