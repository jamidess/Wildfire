// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Opt-in numeric LinearRGBA8 -> FullChainAreaBox RGBA32F producer/cache adapter.
// One render-owner thread. The dedicated inbox must outlive this owner and MUST
// NOT also be consumed by NativeCopyTextureCache or another stream/dispatcher.
// This component neither activates viewer rendering nor changes source samplers.
#pragma once
#include "firedodo_native_asset_cache.h"
#include "firedodo_native_texture_finalizer.h"
#include "firedodo_viewer_texture_inbox.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <utility>
#include <vector>

namespace firedodo_native
{
struct NativeFinalizedTextureStreamConfig
{
    // No eviction: leave at least one output beyond all current publications.
    // Retained DIRECT versions and in-flight jobs can still cause backpressure.
    std::size_t maxEntries = 2;
    std::uint64_t cpuBytes = 32ull * 1024 * 1024;
    NativeTextureFinalizerConfig finalizer{};
    NativeAssetCacheBudget cacheBudget{};
    // Fixed at create. Controlled per-job sessions offer their already captured
    // CPU source explicitly; this mode NEVER consumes even the private inbox.
    bool frozenSourceOnly = false;
    NativeTextureFinalizer* externalFinalizer = nullptr; // One exclusive cache-owned source session.
};

struct NativeFinalizedTextureStreamLookup
{
    TextureCopyMiss reason = TextureCopyMiss::NeedCpuPayload;
    std::uint64_t resource = 0, epoch = 0, generation = 0;
    std::uint64_t publishedRevision = 0, pendingRevision = 0;
    // PendingCopy covers COPY or COMPUTE here; completed output still awaits
    // acquire(actual DIRECT reservation) before it becomes a cache publication.
};

struct NativeFinalizedTextureStreamTelemetry
{
    NativeTextureFinalizerTelemetry finalizer{};
    std::uint64_t cpuBytes = 0, acceptedUpdates = 0, publishedUpdates = 0;
    std::uint64_t coalescedUpdates = 0, rejectedUpdates = 0, staleUpdates = 0;
    std::uint64_t removals = 0, backpressure = 0, importBudgetRetries = 0;
    std::uint64_t admittedJobs = 0, admittedBytes = 0;
    std::uint64_t completedOffers = 0; // Opaque memo hits; no producer admission.
    std::uint64_t epoch = 0, generation = 0, maxDirectReservation = 0, completedDirectValue = 0;
    std::size_t entries = 0, pending = 0, completedUnpublished = 0, published = 0;
    bool closing = false, poisoned = false;
};

class NativeFinalizedTextureStream
{
    struct Entry
    {
        std::uint64_t resource = 0, generation = 0, highestRevision = 0;
        SkyTextureSnapshot waiting;
        std::uint64_t waitingBytes = 0;
        NativeTextureFinalizeTicket job{};
        NativeFinalizedTexture completed, published;
        bool removed = false, cancelling = false;
        NativePublishedCopySource waitingPublished;
    };
    struct State
    {
        NativeFinalizedTextureStreamConfig config;
        ViewerTextureInbox* inbox = nullptr; // Explicit lifetime/single-consumer precondition.
        Microsoft::WRL::ComPtr<ID3D12Device> device;
        NativeTextureFinalizer finalizer;
        bool externalSession = false, cacheReleased = false;
        NativeTextureFinalizer& producer() noexcept { return config.externalFinalizer ? *config.externalFinalizer : finalizer; }
        const NativeTextureFinalizer& producer() const noexcept { return config.externalFinalizer ? *config.externalFinalizer : finalizer; }
        HRESULT producerError(HRESULT reason) noexcept
        {
            const auto child = producer().failureReason();
            if (FAILED(child)) return poison(child);
            // A healthy pre-Execute failure is local to this session. It must
            // not poison the persistent producer/public COPY authority.
            return config.externalFinalizer ? reason : poison(reason);
        }
        NativeAssetCache cache;
        std::vector<Entry> entries;
        NativeFinalizedTextureStreamTelemetry stats;
        std::uint64_t epoch = 0, generation = 0, cpuBytes = 0, maxDirectReservation = 0;
        HRESULT failure = S_OK;
        bool closing = false;

        HRESULT poison(HRESULT reason) noexcept
        {
            if (SUCCEEDED(reason)) reason = E_FAIL;
            if (SUCCEEDED(failure)) failure = reason;
            if (!config.externalFinalizer) finalizer.poisonUncertainSubmission(failure);
            cache.poison();
            return failure;
        }
        HRESULT health() noexcept
        {
            if (FAILED(failure)) return failure;
            if (config.externalFinalizer)
            {
                const auto producerFailure = producer().failureReason();
                if (FAILED(producerFailure)) return poison(producerFailure);
                auto* source = producer().borrowedCopyOwner();
                if (!source) return poison(E_UNEXPECTED);
                const auto sourceFailure = source->failureReason();
                if (FAILED(sourceFailure))
                {
                    producer().poisonUncertainSubmission(sourceFailure);
                    return poison(sourceFailure);
                }
            }
            const HRESULT hr = device->GetDeviceRemovedReason();
            return FAILED(hr) ? poison(hr) : S_OK;
        }
        Entry* find(std::uint64_t resource) noexcept
        {
            for (auto& entry : entries) if (entry.resource == resource) return &entry;
            return nullptr;
        }
        void dropWaiting(Entry& entry) noexcept
        {
            const auto cancelled = entry.waitingPublished.cancel();
            if (FAILED(cancelled)) { (void)poison(cancelled); return; }
            entry.waitingPublished = {};
            cpuBytes -= entry.waitingBytes;
            entry.waiting = {}; entry.waitingBytes = 0;
        }
        HRESULT cancel(Entry& entry) noexcept
        {
            if (entry.job.valid())
            {
                const HRESULT hr = config.externalFinalizer ? producer().cancelAndObserve(entry.job) : finalizer.cancel(entry.job);
                if (FAILED(hr)) return producerError(hr);
                if (config.externalFinalizer && hr == S_FALSE)
                { entry.cancelling = true; return S_FALSE; }
                // Owned mode retains its original producer-wide close gate.
                entry.job = {}; entry.cancelling = false;
            }
            entry.completed.reset();
            return S_OK;
        }
        HRESULT remove(Entry& entry) noexcept
        {
            if (!entry.resource) return S_OK;
            if (!entry.removed) ++stats.removals;
            entry.removed = true;
            dropWaiting(entry);
            if (FAILED(failure)) return failure;
            return cancel(entry);
        }
        // Immediate logical gates do not require destructive inbox consumption.
        // Physical cache invalidation is deferred until DIRECT retirement; this
        // avoids the legacy invalidateAsset's fallible in-flight retirement path.
        HRESULT observeInbox() noexcept
        {
            if (!inbox) return poison(E_UNEXPECTED);
            const auto currentGeneration = inbox->generation();
            if (currentGeneration != generation || inbox->epoch() != epoch || !inbox->enabled())
            {
                for (auto& entry : entries)
                {
                    const HRESULT hr = remove(entry);
                    if (FAILED(hr)) return hr;
                }
                generation = currentGeneration;
            }
            for (auto& entry : entries)
                if (entry.resource && !entry.removed &&
                    inbox->pendingStatus(entry.resource, epoch) == TextureCopyMiss::Removed)
                {
                    const HRESULT hr = remove(entry);
                    if (FAILED(hr)) return hr;
                }
            return S_OK;
        }
        HRESULT reclaimRemoved() noexcept
        {
            for (auto& entry : entries)
            {
                if (!entry.resource || !entry.removed || entry.job.valid()) continue;
                if (entry.published.valid())
                {
                    if (cache.textureMaxConsumerFenceValue(entry.resource) > cache.completedFenceValue()) continue;
                    try
                    {
                        // Keep this independent token through the entire call.
                        // Even an unexpected exception cannot free its resource.
                        if (!cache.invalidateAsset(entry.resource)) return poison(E_UNEXPECTED);
                    }
                    catch (const std::bad_alloc&) { return poison(E_OUTOFMEMORY); }
                    catch (...) { return poison(E_FAIL); }
                    entry.published.reset();
                }
                // A new generation may already have supplied its next update
                // while the old publication was protected by DIRECT. Preserve
                // that bounded waiting payload, but never expose old N again.
                if (!closing && entry.waitingBytes && entry.generation == generation &&
                    inbox->enabled() && inbox->epoch() == epoch && inbox->generation() == generation &&
                    inbox->pendingStatus(entry.resource, epoch) != TextureCopyMiss::Removed)
                    entry.removed = false;
                else { dropWaiting(entry); entry = {}; }
            }
            return S_OK;
        }
        HRESULT observe() noexcept
        {
            if (FAILED(failure)) return failure;
            const HRESULT healthy = health();
            if (FAILED(healthy)) return healthy;
            const HRESULT polled = producer().poll();
            if (FAILED(polled)) return producerError(polled);
            HRESULT hr = observeInbox();
            if (FAILED(hr)) return hr;
            hr = reclaimRemoved();
            if (FAILED(hr)) return hr;
            for (auto& entry : entries)
            {
                if (!entry.job.valid()) continue;
                if (entry.cancelling)
                {
                    hr = cancel(entry);
                    if (FAILED(hr)) return hr;
                    continue;
                }
                hr = producer().takeCompleted(entry.job, entry.completed);
                if (hr == E_PENDING) continue;
                if (FAILED(hr)) return producerError(hr);
                if (hr != S_OK) return poison(E_UNEXPECTED);
                entry.job = {};
            }
            return S_OK;
        }
        void accept(ViewerTextureInbox::Event&& event) noexcept
        {
            if (event.epoch != epoch || event.generation != generation)
            { ++stats.staleUpdates; return; }
            if (event.kind == ViewerTextureInbox::EventKind::Reset)
            {
                for (auto& entry : entries) if (FAILED(remove(entry))) return;
                return;
            }
            auto* entry = find(event.resource);
            if (event.kind == ViewerTextureInbox::EventKind::Remove)
            {
                if (entry) (void)remove(*entry);
                return;
            }
            if (!event.resource || event.resource == completionInvalidValue || !event.revision ||
                event.revision == completionInvalidValue || event.snapshot.resource != event.resource ||
                event.snapshot.revision != event.revision || event.snapshot.validate() != SkyTextureCheck::Ready ||
                event.snapshot.format != SkyTextureFormat::LinearRGBA8 || event.snapshot.mips.size() != 1)
            { ++stats.rejectedUpdates; return; }
            if (entry && ((entry->removed && !entry->waitingBytes && entry->generation == event.generation) ||
                (entry->generation == event.generation && event.revision <= entry->highestRevision)))
            { ++stats.staleUpdates; return; }
            const auto size = skyTextureMipBytes(event.snapshot);
            const auto replaceBytes = entry ? entry->waitingBytes : 0;
            if (size > config.cpuBytes || size > config.cpuBytes - (cpuBytes - replaceBytes))
            { ++stats.backpressure; ++stats.rejectedUpdates; return; }
            if (!entry)
            {
                for (auto& value : entries) if (!value.resource) { entry = &value; break; }
                if (!entry) { ++stats.backpressure; ++stats.rejectedUpdates; return; }
            }
            // Sharing can allocate; finish it before replacing any old work.
            try { shareSkyTextureMips(event.snapshot); }
            catch (...) { ++stats.backpressure; ++stats.rejectedUpdates; return; }
            const bool coalesced = entry->waitingBytes || entry->job.valid() || entry->completed.valid();
            if (FAILED(cancel(*entry))) return;
            dropWaiting(*entry);
            if (FAILED(failure)) return;
            const bool protectedOldGeneration = entry->removed && entry->published.valid();
            entry->resource = event.resource; entry->generation = generation;
            entry->highestRevision = event.revision; entry->removed = protectedOldGeneration;
            entry->waiting = std::move(event.snapshot); entry->waitingBytes = size;
            cpuBytes += size; ++stats.acceptedUpdates;
            if (coalesced) ++stats.coalescedUpdates;
        }
        std::uint64_t footprint(const SkyTextureSnapshot& source) noexcept
        {
            D3D12_RESOURCE_DESC desc{};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            desc.Width = source.mips[0].width; desc.Height = source.mips[0].height;
            desc.DepthOrArraySize = desc.MipLevels = 1;
            desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; desc.SampleDesc.Count = 1;
            UINT64 result = 0;
            device->GetCopyableFootprints(&desc, 0, 1, 0, nullptr, nullptr, nullptr, &result);
            return result;
        }
    };
    std::unique_ptr<State> mState;

public:
    NativeFinalizedTextureStream() = default;
    NativeFinalizedTextureStream(const NativeFinalizedTextureStream&) = delete;
    NativeFinalizedTextureStream& operator=(const NativeFinalizedTextureStream&) = delete;
    ~NativeFinalizedTextureStream()
    {
        // Explicit close S_OK is the sole normal destruction gate. No destructor
        // device queries or waits, including after known loss. Preserve cache,
        // tokens, COPY/COMPUTE jobs and every shared physical budget owner.
        if (mState) (void)mState.release();
    }

    HRESULT create(ID3D12Device* device, std::uint64_t epoch, ViewerTextureInbox& dedicatedInbox,
        const NativeFinalizedTextureStreamConfig& config = {}) noexcept
    {
        if (mState) return E_UNEXPECTED;
        if (!device || !epoch || epoch == completionInvalidValue || !config.maxEntries || config.maxEntries > 64 ||
            config.maxEntries >= config.finalizer.maxLiveOutputs || !config.cpuBytes ||
            config.cpuBytes == completionInvalidValue || !config.cacheBudget.valid() ||
            config.cacheBudget.maxEntries < config.maxEntries ||
            (config.externalFinalizer && (!config.frozenSourceOnly ||
                !config.externalFinalizer->borrowedCopyOwner() ||
                config.externalFinalizer->borrowedCopyOwner()->copyTimeline().deviceEpoch != epoch))) return E_INVALIDARG;
        try
        {
            auto state = std::make_unique<State>();
            state->config = config; state->epoch = epoch; state->device = device;
            state->inbox = &dedicatedInbox; state->generation = dedicatedInbox.generation();
            state->entries.resize(config.maxEntries);
            HRESULT hr = state->cache.create(device, config.cacheBudget, epoch);
            if (FAILED(hr)) return hr;
            auto finalizerConfig = config.finalizer;
            finalizerConfig.sourceCopy.deviceEpoch = epoch;
            if (config.externalFinalizer)
            {
                hr = config.externalFinalizer->acquireBorrowedSession();
                if (hr != S_OK) return hr == S_FALSE ? E_PENDING : hr;
                state->externalSession = true; // Last operation before noexcept publication.
            }
            else
            {
                hr = state->finalizer.create(device, finalizerConfig);
                if (FAILED(hr)) return hr;
            }
            mState = std::move(state);
            return S_OK;
        }
        catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch (...) { return E_FAIL; }
    }

    // Each independent zero disables that phase. In particular (0,0,0,0) only
    // observes/reclaims: it never pops events, enqueues, submits or publishes.
    // Admission bytes are actual RGBA8 COPY footprints, including row padding.
    // A waiting job above the caller's whole allowance or output budget remains
    // bounded and retryable; this no-eviction owner promises no automatic progress
    // until the caller changes its allowance or releases protected allocations.
    HRESULT pump(unsigned maxEvents, unsigned maxCopyJobs, unsigned maxPostJobs,
        std::uint64_t maxAdmissionBytes) noexcept
    {
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        if (FAILED(state.failure)) return state.failure;
        if (state.closing) return E_ABORT;
        state.stats.admittedJobs = state.stats.admittedBytes = 0;
        HRESULT hr = state.observe();
        if (FAILED(hr)) return hr;
        if (!state.inbox->enabled() || state.inbox->epoch() != state.epoch) return S_FALSE;
        ViewerTextureInbox::Event event;
        const auto eventLimit = state.config.frozenSourceOnly ? 0u : (std::min)(maxEvents, 256u);
        for (unsigned count = 0; count < eventLimit && state.inbox->tryPop(event); ++count)
        {
            state.accept(std::move(event));
            if (FAILED(state.failure)) return state.failure;
        }
        hr = state.reclaimRemoved();
        if (FAILED(hr)) return hr;
        const auto jobLimit = (std::min)(maxCopyJobs, static_cast<unsigned>(state.config.finalizer.maxJobs));
        for (auto& entry : state.entries)
        {
            if (state.stats.admittedJobs >= jobLimit || !maxAdmissionBytes) break;
            if (!entry.resource || entry.removed || !entry.waitingBytes || entry.job.valid() || entry.completed.valid()) continue;
            const auto size = state.footprint(entry.waiting);
            if (!size || size == completionInvalidValue) return state.poison(E_FAIL);
            if (size > maxAdmissionBytes - state.stats.admittedBytes) { ++state.stats.backpressure; continue; }
            NativeTextureFinalizePlan plan;
            plan.mipMode = NativeTextureMipMode::FullChainAreaBox;
            NativeTextureFinalizeTicket ticket;
            hr = state.config.externalFinalizer ?
                state.producer().enqueueBorrowed(entry.waitingPublished, entry.resource, entry.highestRevision, plan, ticket) :
                state.finalizer.enqueue(entry.waiting, entry.resource, entry.highestRevision, plan, ticket);
            if (hr == S_FALSE || hr == E_OUTOFMEMORY)
            { ++state.stats.backpressure; continue; }
            if (FAILED(hr))
            {
                const auto child = state.producer().failureReason();
                if (FAILED(child)) return state.poison(child);
                // This profile cannot admit that source/device combination.
                // Keep N and reject only this newer CPU update.
                ++state.stats.rejectedUpdates; state.dropWaiting(entry); continue;
            }
            entry.job = ticket;
            state.dropWaiting(entry);
            ++state.stats.admittedJobs; state.stats.admittedBytes += size;
        }
        hr = state.producer().pump(maxCopyJobs, maxPostJobs);
        if (FAILED(hr)) return state.producerError(hr);
        return state.observe();
    }

    // Controlled source admission only in the immutable frozen-source mode.
    // Preserve resource/revision, selected base pixels and captured sampler;
    // do not reoffer through prepareRaw, which would rename/reset that metadata.
    // This copies bounded CPU metadata/payload as needed but never Executes.
    HRESULT offerFrozenSource(const SkyTextureSnapshot& source) noexcept
    {
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        if (FAILED(state.failure)) return state.failure;
        if (state.closing) return E_ABORT;
        if (!state.config.frozenSourceOnly || state.config.externalFinalizer) return E_UNEXPECTED;
        if (source.validate() != SkyTextureCheck::Ready || source.format != SkyTextureFormat::LinearRGBA8 ||
            source.mips.size() != 1 || source.resource == completionInvalidValue ||
            source.revision == completionInvalidValue) return E_INVALIDARG;
        HRESULT hr = state.observe();
        if (FAILED(hr)) return hr;
        if (!state.inbox->enabled() || state.inbox->epoch() != state.epoch) return E_ABORT;
        const auto bytes = skyTextureMipBytes(source);
        if (bytes > state.config.cpuBytes) return E_OUTOFMEMORY;
        const auto accepted = state.stats.acceptedUpdates;
        try
        {
            ViewerTextureInbox::Event event;
            event.resource = source.resource; event.revision = source.revision;
            event.epoch = state.epoch; event.generation = state.generation;
            event.source = ViewerTextureSource::CpuReoffer;
            event.snapshot = source;
            state.accept(std::move(event));
        }
        catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch (...) { return E_FAIL; }
        if (FAILED(state.failure)) return state.failure;
        return state.stats.acceptedUpdates != accepted ? S_OK : S_FALSE;
    }

    // Exact cache-minted neutral source PIN. No COPY enqueue and no public
    // inbox pop. Commit occurs only after all bounded metadata is accepted.
    HRESULT offerPublishedSource(NativePublishedCopySource& source) noexcept
    {
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        if (FAILED(state.failure)) return state.failure;
        if (state.closing) return E_ABORT;
        if (!state.config.externalFinalizer || !state.config.frozenSourceOnly || !source.valid() ||
            source.queue() != state.producer().borrowedCopyOwner()) return E_INVALIDARG;
        const auto& snapshot = source.snapshot();
        if (state.find(snapshot.resource)) return E_INVALIDARG; // Immutable one-off packet.
        auto hr = source.validateLogical(); if (hr != S_OK) return hr;
        hr = state.observe(); if (FAILED(hr)) return hr;
        const auto accepted = state.stats.acceptedUpdates;
        try
        {
            ViewerTextureInbox::Event event;
            event.resource = snapshot.resource; event.revision = snapshot.revision;
            event.epoch = state.epoch; event.generation = state.generation;
            event.source = ViewerTextureSource::CpuReoffer; event.snapshot = snapshot;
            state.accept(std::move(event));
        }
        catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch (...) { return E_FAIL; }
        if (FAILED(state.failure)) return state.failure;
        if (state.stats.acceptedUpdates == accepted) return S_FALSE;
        auto* entry = state.find(snapshot.resource);
        if (!entry || !entry->waitingBytes) return state.poison(E_UNEXPECTED);
        entry->waitingPublished = std::move(source); return S_OK;
    }

private:
    friend class NativeFinalizedOnceTextures;
    // Stage a completed output only after the owning Once factory validated
    // every captured source byte through the public cache's packet factory.
    // Stage a completed output from this exact persistent producer. This grants
    // no DIRECT consumer reservation: each new session imports only in acquire.
    HRESULT offerCompletedFrozenSource(const SkyTextureSnapshot& source,
        const NativeFinalizedTexture& completed) noexcept
    {
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        if (FAILED(state.failure)) return state.failure;
        if (state.closing) return E_ABORT;
        if (!state.config.externalFinalizer || !state.config.frozenSourceOnly ||
            source.validate() != SkyTextureCheck::Ready || source.format != SkyTextureFormat::LinearRGBA8 ||
            source.mips.size() != 1 || !completed.valid() || state.find(source.resource)) return E_INVALIDARG;
        HRESULT hr = state.observe(); if (FAILED(hr)) return hr;
        const auto& info = completed.info();
        NativeTextureMipLayout layout;
        if (!makeNativeTextureMipLayout(source.mips[0].width, source.mips[0].height,
                NativeTextureMipMode::FullChainAreaBox, layout) ||
            info.deviceEpoch != state.epoch || info.resource != source.resource || info.revision != source.revision ||
            info.sourceResource != source.resource || info.sourceRevision != source.revision ||
            info.conversion != NativeTextureConversion::LinearRGBA8ToRGBA32F ||
            info.mipMode != NativeTextureMipMode::FullChainAreaBox || info.mipLevels != layout.count ||
            info.width != source.mips[0].width || info.height != source.mips[0].height ||
            info.role != source.role || info.wrapU != source.u || info.wrapV != source.v || info.filter != source.filter ||
            info.completion.timeline != state.producer().sourceConsumerTimeline() ||
            !completed.matchesDevice(state.device.Get())) return E_INVALIDARG;
        for (auto& entry : state.entries)
            if (!entry.resource)
            {
                entry.resource = source.resource; entry.generation = state.generation;
                entry.highestRevision = source.revision; entry.completed = completed;
                ++state.stats.acceptedUpdates; ++state.stats.completedOffers;
                return S_OK;
            }
        return S_FALSE;
    }

public:
    // CPU copy of an opaque completed token, never a cached lease or permission
    // for another DIRECT domain. Used only after this session prepared a packet.
    HRESULT retainCompleted(std::uint64_t resource, std::uint64_t revision,
        NativeFinalizedTexture& output) noexcept
    {
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        if (FAILED(state.failure)) return state.failure;
        if (state.closing || !state.config.externalFinalizer || !state.config.frozenSourceOnly) return E_ABORT;
        const auto* entry = state.find(resource);
        if (!entry || entry->removed || entry->highestRevision != revision) return S_FALSE;
        const auto& token = entry->published.valid() ? entry->published : entry->completed;
        if (!token.valid() || token.info().revision != revision) return S_FALSE;
        output = token; return S_OK;
    }

    NativeFinalizedTextureStreamLookup lookup(std::uint64_t resource, std::uint64_t epoch) noexcept
    {
        NativeFinalizedTextureStreamLookup result; result.resource = resource;
        if (!mState) { result.reason = TextureCopyMiss::Disabled; return result; }
        auto& state = *mState;
        result.epoch = state.epoch; result.generation = state.generation;
        const auto fail = [&result](TextureCopyMiss reason) { result.reason = reason; return result; };
        if (!resource || resource == completionInvalidValue) return fail(TextureCopyMiss::InvalidRequest);
        if (epoch != state.epoch) return fail(TextureCopyMiss::StaleEpoch);
        if (FAILED(state.failure)) return fail(TextureCopyMiss::Poisoned);
        if (state.closing) return fail(TextureCopyMiss::Closing);
        if (FAILED(state.observe())) return fail(TextureCopyMiss::Poisoned);
        result.generation = state.generation;
        if (!state.inbox->enabled()) return fail(TextureCopyMiss::Disabled);
        if (state.inbox->epoch() != state.epoch) return fail(TextureCopyMiss::StaleEpoch);
        const auto inboxStatus = state.inbox->pendingStatus(resource, epoch);
        if (inboxStatus == TextureCopyMiss::Removed) return fail(inboxStatus);
        auto* entry = state.find(resource);
        result.pendingRevision = state.inbox->pendingRevision(resource, epoch);
        if (entry)
        {
            if (entry->removed || entry->generation != state.generation) return fail(TextureCopyMiss::Removed);
            if (entry->waitingBytes || entry->job.valid() || entry->completed.valid())
                result.pendingRevision = (std::max)(result.pendingRevision, entry->highestRevision);
            if (entry->published.valid())
            {
                result.publishedRevision = entry->published.info().revision;
                return fail(TextureCopyMiss::Ready);
            }
            if (entry->job.valid() || entry->completed.valid()) return fail(TextureCopyMiss::PendingCopy);
            if (entry->waitingBytes) return fail(TextureCopyMiss::PendingAdmission);
        }
        return fail(inboxStatus);
    }

    // Existing NativeAssetCache DIRECT scalar contract, NOT an independent
    // completion proof: all successful calls/retire observations must use ONE
    // caller-owned DIRECT fence domain for this owner. Reserve before recording;
    // retain this owner through actual completion, even for abandoned recording.
    // The caller must safely signal/observe any reservation it relinquishes.
    HRESULT acquire(std::uint64_t resource, std::uint64_t epoch,
        std::uint64_t actualDirectReservation, NativeCachedTextureLease& output) noexcept
    {
        output = {};
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        if (FAILED(state.failure)) return state.failure;
        if (!actualDirectReservation || actualDirectReservation == completionInvalidValue ||
            actualDirectReservation <= state.cache.completedFenceValue()) return E_INVALIDARG;
        const auto found = lookup(resource, epoch);
        if (FAILED(state.failure)) return state.failure;
        if (found.reason == TextureCopyMiss::Closing) return E_ABORT;
        if (found.reason == TextureCopyMiss::InvalidRequest || found.reason == TextureCopyMiss::StaleEpoch)
            return E_INVALIDARG;
        if (found.reason == TextureCopyMiss::Removed || found.reason == TextureCopyMiss::Disabled) return S_FALSE;
        auto* entry = state.find(resource);
        if (!entry) return E_PENDING;
        if (entry->completed.valid() && entry->completed.info().revision >= found.pendingRevision)
        {
            NativeCachedTextureLease imported;
            const HRESULT hr = state.cache.registerFinalizedGpuTexture(entry->completed, actualDirectReservation, imported);
            if (hr == S_OK)
            {
                entry->published = entry->completed; entry->completed.reset();
                ++state.stats.publishedUpdates;
            }
            else if (hr == E_OUTOFMEMORY)
            {
                ++state.stats.importBudgetRetries;
                if (!entry->published.valid()) return hr;
            }
            else return state.poison(hr);
        }
        if (!entry->published.valid()) return E_PENDING;
        const HRESULT hr = state.cache.acquireResidentTexture(resource, entry->published.info().revision,
            actualDirectReservation, output);
        if (FAILED(hr)) return state.poison(hr);
        if (hr != S_OK) return state.poison(E_UNEXPECTED);
        state.maxDirectReservation = (std::max)(state.maxDirectReservation, actualDirectReservation);
        return S_OK;
    }

    // The caller supplies an observed value from that exact DIRECT domain.
    // No queue Signal/Wait, CPU wait, or inference from COPY/COMPUTE occurs here.
    HRESULT retire(std::uint64_t observedActualDirectCompleted) noexcept
    {
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        if (FAILED(state.failure)) return state.failure;
        const HRESULT healthy = state.health();
        if (FAILED(healthy)) return healthy;
        if (observedActualDirectCompleted == completionInvalidValue) return state.poison(DXGI_ERROR_DEVICE_REMOVED);
        if (observedActualDirectCompleted < state.cache.completedFenceValue()) return E_INVALIDARG;
        const HRESULT hr = state.cache.retire(observedActualDirectCompleted);
        if (FAILED(hr)) return state.poison(hr);
        return state.reclaimRemoved();
    }

    HRESULT closeNonBlocking() noexcept
    {
        if (!mState) return S_OK;
        auto& state = *mState;
        if (FAILED(state.failure)) return state.failure;
        const HRESULT healthy = state.health();
        if (FAILED(healthy)) return healthy;
        state.closing = true;
        for (auto& entry : state.entries)
        {
            const HRESULT hr = state.remove(entry);
            if (FAILED(hr)) return hr;
        }
        HRESULT hr = state.producer().poll();
        if (FAILED(hr)) return state.producerError(hr);
        hr = state.reclaimRemoved();
        if (FAILED(hr)) return hr;
        if (!state.cacheReleased && state.cache.completedFenceValue() < state.maxDirectReservation) return S_FALSE;
        if (state.config.externalFinalizer)
        {
            for (const auto& entry : state.entries) if (entry.job.valid()) return S_FALSE;
            if (!state.cacheReleased) { state.cache.clear(); state.cacheReleased = true; }
            hr = state.producer().releaseBorrowedSession();
            if (hr == S_OK) { state.externalSession = false; mState.reset(); }
            return hr;
        }
        // All cache consumer reservations are observed and old retirement holds
        // have passed cache.retire. No live/current output is released early.
        hr = state.finalizer.closeNonBlocking();
        if (FAILED(hr)) return state.poison(hr);
        if (hr == S_OK) { state.cache.clear(); mState.reset(); }
        return hr;
    }

    HRESULT failureReason() const noexcept { return mState ? mState->failure : S_OK; }
    void poisonUncertainSubmission(HRESULT reason = E_FAIL) noexcept
    {
        if (mState)
        {
            mState->producer().poisonUncertainSubmission(reason);
            (void)mState->poison(reason);
        }
    }
    NativeFinalizedTextureStreamTelemetry telemetry() const noexcept
    {
        NativeFinalizedTextureStreamTelemetry result;
        if (!mState) return result;
        const auto& state = *mState;
        result = state.stats; result.finalizer = state.producer().telemetry();
        result.cpuBytes = state.cpuBytes; result.epoch = state.epoch; result.generation = state.generation;
        result.maxDirectReservation = state.maxDirectReservation;
        result.completedDirectValue = state.cache.completedFenceValue();
        result.closing = state.closing; result.poisoned = FAILED(state.failure);
        for (const auto& entry : state.entries)
        {
            if (!entry.resource) continue;
            ++result.entries;
            if (entry.waitingBytes || entry.job.valid() || entry.completed.valid()) ++result.pending;
            if (entry.completed.valid()) ++result.completedUnpublished;
            if (entry.published.valid()) ++result.published;
        }
        return result;
    }
    // Borrowed test Wait gates only. Do not signal component fences or submit
    // external work touching component resources. No DIRECT fence is owned here.
    ID3D12CommandQueue* copyQueue() const noexcept { return mState ? mState->producer().copyQueue() : nullptr; }
    ID3D12CommandQueue* postQueue() const noexcept { return mState ? mState->producer().postQueue() : nullptr; }
};
}
