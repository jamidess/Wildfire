// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Optional immutable geometry owner for the real Grass/Simple resource path.
// One packet, one stable logical resource/revision, no world cache or viewer
// activation. Materials, draw metadata, textures and pose stay with the caller.
#pragma once

#include "firedodo_native_grass.h"
#include "firedodo_native_geometry_copy_queue.h"
#include "firedodo_native_grass_geometry_cache.h"

#include <cstring>
#include <memory>
#include <utility>

namespace firedodo_native
{
class NativeCopyGeometryBinding;

class GrassGeometryCopyPacket
{
    friend class NativeCopyGeometryBinding;
    struct State
    {
        GeometrySnapshot geometry;
        GrassIdentity source{};
        NativeGeometryCopyQueue queue;
        Microsoft::WRL::ComPtr<ID3D12Fence> consumerFence;
        Microsoft::WRL::ComPtr<IUnknown> consumerQueueIdentity;
        TimelineKey consumer{};
        NativeGeometryCopyTicket ticket{};
        // Shared context retains the physical service even if its outer owner
        // is abandoned. Explicit service close still waits for this packet.
        GrassGeometryCache::Context cache;
        GrassGeometryCache::Ticket cachedTicket{};
        NativeGeometryCacheLease cachedPin{};
        NativeGeometryCopyView cachedView{};
        std::size_t bindingBorrows = 0;
        bool created = false, submitted = false, closing = false;
    };
    std::unique_ptr<State> m;
    bool mAttempted = false;
    static HRESULT pending(HRESULT hr) noexcept { return hr == S_FALSE ? E_PENDING : hr; }

    HRESULT borrowBinding() noexcept
    {
        if (!created() || m->closing || poisoned()) return E_UNEXPECTED;
        if (m->cache && m->cache->closing) return E_ABORT;
        if (m->bindingBorrows == 16) return E_OUTOFMEMORY;
        ++m->bindingBorrows;
        if (m->cache) ++m->cache->stats.bindingBorrows;
        return S_OK;
    }
    void releaseBinding() noexcept
    {
        if (m && m->bindingBorrows)
        { --m->bindingBorrows; if (m->cache) --m->cache->stats.bindingBorrows; }
    }

    HRESULT acquire(NativeGeometryCopyLease& lease, NativeGeometryCopyView& view) noexcept
    {
        lease = {}; view = {};
        if (!m || !m->created) return E_UNEXPECTED;
        if (m->closing) return E_ABORT;
        if (m->cache) return GrassGeometryCache::acquire(m->cache, m->cachedTicket, lease, view);
        return pending(m->queue.acquire(m->ticket, m->consumer, lease, view));
    }
    HRESULT cancel(NativeGeometryCopyLease lease) noexcept
    {
        if (!m) return E_UNEXPECTED;
        return m->cache ? GrassGeometryCache::cancel(m->cache, m->cachedTicket, lease) : m->queue.cancel(lease);
    }
    HRESULT seal(NativeGeometryCopyLease lease) noexcept
    {
        if (!m) return E_UNEXPECTED;
        if (m->cache) return GrassGeometryCache::seal(m->cache, m->cachedTicket, lease);
        CompletionPoint point;
        return m->queue.seal(lease, point);
    }
public:
    GrassGeometryCopyPacket() = default;
    GrassGeometryCopyPacket(const GrassGeometryCopyPacket&) = delete;
    GrassGeometryCopyPacket& operator=(const GrassGeometryCopyPacket&) = delete;
    GrassGeometryCopyPacket(GrassGeometryCopyPacket&&) = delete;
    GrassGeometryCopyPacket& operator=(GrassGeometryCopyPacket&&) = delete;
    ~GrassGeometryCopyPacket()
    {
        // Explicit close is the only runtime teardown. Forgotten close or
        // uncertain use keeps the whole packet, fence and queue together.
        if (m) (void)m.release();
    }
    static NativeGeometryCopyConfig defaultConfig() noexcept
    {
        NativeGeometryCopyConfig value;
        value.slotCount = 1; value.uploadBytes = 12ull * 1024 * 1024;
        value.destinationBytes = 16ull * 1024 * 1024; value.maxVersions = 1;
        return value;
    }

    // Captures only geometry bytes and original source identity. The COPY is
    // queued, not submitted: poll() is the explicit bounded progress operation.
    HRESULT create(ID3D12Device* device, ID3D12CommandQueue* directQueue,
        const GrassSnapshot& source, const NativeGeometryCopyConfig& config = defaultConfig()) noexcept
    {
        if (mAttempted || m) return E_UNEXPECTED;
        if (!device || !directQueue || directQueue->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_DIRECT ||
            !source.ready() || !source.identity().valid() || source.vertices().empty() || source.indices().empty())
            return E_INVALIDARG;
        mAttempted = true;
        try
        {
            auto candidate = std::make_unique<State>();
            candidate->source = source.identity();
            const auto identity = directQueue->QueryInterface(IID_PPV_ARGS(&candidate->consumerQueueIdentity));
            if (FAILED(identity)) return identity;
            const GeometrySnapshotSource geometry{1, 1,
                reinterpret_cast<const std::uint8_t*>(source.vertices().data()),
                static_cast<std::uint64_t>(source.vertices().size()) * sizeof(GrassVertex),
                static_cast<std::uint32_t>(sizeof(GrassVertex)), source.indices().data(), source.indices().size()};
            const auto captured = GeometrySnapshot::capture(geometry, candidate->geometry);
            if (captured != GeometrySnapshotCheck::Ready)
                return captured == GeometrySnapshotCheck::AllocationFailure ? E_OUTOFMEMORY : E_INVALIDARG;
            HRESULT hr = candidate->queue.create(device, config);
            if (SUCCEEDED(hr)) hr = device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&candidate->consumerFence));
            // This fence is dedicated to geometry seal(). CloudCommandContext
            // owns/signals a DIFFERENT fence and must never be registered here.
            if (SUCCEEDED(hr)) hr = candidate->queue.registerConsumerTimeline(QueueKind::Direct,
                directQueue, candidate->consumerFence.Get(), candidate->consumer);
            if (SUCCEEDED(hr)) hr = candidate->queue.enqueue(candidate->geometry, candidate->ticket);
            if (hr != S_OK)
            {
                // No external use exists. A poisoned/uncertain queue still
                // refuses close and is kept as one intact packet owner.
                if (candidate->queue.closeNonBlocking() != S_OK) m = std::move(candidate);
                return pending(hr);
            }
            candidate->created = true; m = std::move(candidate); return S_OK;
        }
        catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch (...) { return E_FAIL; }
    }

    // Uses one stable family identity, not the transient pool/buffer address.
    // Same-revision exact byte/layout comparison is the cache authority. No
    // COPY is submitted here and an older published N is never substituted.
    HRESULT createCached(GrassGeometryCache& cache, const GrassSnapshot& source, GrassGeometryFamily family) noexcept
    {
        if (mAttempted || m) return E_UNEXPECTED;
        if (!cache.created() || !source.ready() || !source.identity().valid() ||
            source.vertices().empty() || source.indices().empty()) return E_INVALIDARG;
        mAttempted = true;
        try
        {
            auto candidate = std::make_unique<State>(); candidate->source = source.identity();
            const GeometrySnapshotSource geometry{1, 1,
                reinterpret_cast<const std::uint8_t*>(source.vertices().data()),
                static_cast<std::uint64_t>(source.vertices().size()) * sizeof(GrassVertex),
                static_cast<std::uint32_t>(sizeof(GrassVertex)), source.indices().data(), source.indices().size()};
            const auto captured = GeometrySnapshot::capture(geometry, candidate->geometry);
            if (captured != GeometrySnapshotCheck::Ready)
                return captured == GeometrySnapshotCheck::AllocationFailure ? E_OUTOFMEMORY : E_INVALIDARG;
            const auto hr = cache.accept(candidate->geometry, family, candidate->cache, candidate->cachedTicket);
            if (hr != S_OK) return hr;
            candidate->created = true; m = std::move(candidate); return S_OK;
        }
        catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch (...) { return E_FAIL; }
    }

    bool created() const noexcept { return m && m->created; }
    bool poisoned() const noexcept
        { return m && (m->cache ? m->cache->cache.telemetry().poisoned : m->queue.telemetry().poisoned); }
    bool matchesConsumerQueue(ID3D12CommandQueue* queue) const noexcept
    {
        if (!created() || m->closing || poisoned() || !queue) return false;
        if (m->cache && m->cache->closing) return false;
        Microsoft::WRL::ComPtr<IUnknown> actual;
        const auto expected = m->cache ? m->cache->queueIdentity.Get() : m->consumerQueueIdentity.Get();
        return SUCCEEDED(queue->QueryInterface(IID_PPV_ARGS(&actual))) && actual.Get() == expected;
    }
    bool matches(const GrassSnapshot& source) const noexcept
    {
        if (!created() || m->closing || poisoned() || !source.ready()) return false;
        if (m->cache && m->cache->closing) return false;
        const auto& identity = source.identity();
        if (identity.frame != m->source.frame || identity.epoch != m->source.epoch ||
            identity.resource != m->source.resource || identity.revision != m->source.revision ||
            m->geometry.vertexStride() != sizeof(GrassVertex) ||
            m->geometry.vertexCount() != source.vertices().size() || m->geometry.indexCount() != source.indices().size())
            return false;
        return std::memcmp(m->geometry.vertexData(), source.vertices().data(),
                   static_cast<std::size_t>(m->geometry.vertexBytes())) == 0 &&
            std::memcmp(m->geometry.indexData(), source.indices().data(),
                   static_cast<std::size_t>(m->geometry.indexBytes())) == 0;
    }

    // No waits and no implicit repeated admission. A queued packet is submitted
    // at most once; publication requires a CPU-observed COPY fence completion.
    HRESULT poll() noexcept
    {
        if (!created()) return E_UNEXPECTED;
        if (m->closing) return E_ABORT;
        if (m->cache) return GrassGeometryCache::pin(m->cache, m->cachedTicket, m->cachedPin, m->cachedView);
        if (!m->submitted)
        {
            const auto submitted = m->queue.submitPending(1);
            if (submitted != S_OK) return pending(submitted);
            m->submitted = true;
        }
        const auto hr = m->queue.poll();
        if (hr != S_OK) return hr;
        NativeGeometryCopyView output;
        return pending(m->queue.ready(m->ticket, output));
    }

    // Pure lookup. The caller explicitly polls before retrying this operation.
    HRESULT view(const GrassSnapshot& source, NativeGeometryCopyView& output) const noexcept
    {
        output = {};
        if (!created()) return E_UNEXPECTED;
        if (m->closing) return E_ABORT;
        if (poisoned()) return m->cache ? m->cache->cache.failureReason() : m->queue.failureReason();
        if (!matches(source)) return E_INVALIDARG;
        if (m->cache)
        {
            if (!m->cachedPin.geometry.valid()) return E_PENDING;
            output = m->cachedView; return S_OK;
        }
        return pending(m->queue.ready(m->ticket, output));
    }
    HRESULT createBinding(const GrassSnapshot& source, NativeCopyGeometryBinding& output) noexcept;
    void poison(HRESULT reason = E_FAIL) noexcept
    {
        if (!m) return;
        if (m->cache) m->cache->cache.poisonUncertainSubmission(reason);
        else m->queue.poisonUncertainSubmission(reason);
    }

    HRESULT closeNonBlocking() noexcept
    {
        // Terminal even when no successful create happened: no packet rearm.
        mAttempted = true;
        if (!m) return S_OK;
        m->closing = true;
        if (m->cache)
        {
            if (poisoned()) return m->cache->cache.failureReason();
            if (m->bindingBorrows) return S_FALSE;
            const auto released = GrassGeometryCache::release(m->cache, m->cachedTicket, m->cachedPin);
            if (released != S_OK) return released;
            m.reset(); return S_OK;
        }
        if (poisoned()) return m->queue.closeNonBlocking();
        // Bindings can carry physical VB/IB views even between recordings.
        // Their owner must be destroyed/cleared BEFORE releasing this packet.
        if (m->bindingBorrows) return S_FALSE;
        const auto hr = m->queue.closeNonBlocking();
        if (hr != S_OK) return hr;
        m.reset(); return S_OK;
    }
    NativeGeometryCopyTelemetry telemetry() const noexcept
        { return m ? (m->cache ? m->cache->cache.telemetry().copy : m->queue.telemetry()) : NativeGeometryCopyTelemetry{}; }
    bool usesCache() const noexcept { return m && m->cache != nullptr; }
    std::uint64_t logicalRevision() const noexcept { return m && m->cache ? m->cachedTicket.revision : (created() ? 1 : 0); }
#if defined(FIREDODO_GEOMETRY_COPY_TEST_HOOKS)
    ID3D12CommandQueue* copyQueueForTesting() const noexcept
    {
#if defined(FIREDODO_GEOMETRY_CACHE_TEST_HOOKS)
        if (m && m->cache) return m->cache->cache.copyQueueForTesting();
#endif
        return m && !m->cache ? m->queue.copyQueueForTesting() : nullptr;
    }
#endif
};

// Borrowed exact physical geometry. Packet must outlive this binding AND all
// resources/command/descriptor owners using it. Destruction before Execute may
// cancel; destruction after possible Execute must poison, never infer retirement.
class NativeCopyGeometryBinding
{
    GrassGeometryCopyPacket* mPacket = nullptr;
    NativeGeometryCopyView mView{};
    NativeGeometryCopyLease mLease{};
    bool mExecutionPossible = false;
    void abandon() noexcept
    {
        if (!mPacket) return;
        if (mExecutionPossible) mPacket->poison();
        else if (mLease.valid()) (void)cancelUnsubmitted();
        mPacket->releaseBinding();
        mPacket = nullptr; mView = {}; mLease = {}; mExecutionPossible = false;
    }
    void transition(ID3D12GraphicsCommandList* list, D3D12_RESOURCE_STATES vertexFrom,
        D3D12_RESOURCE_STATES vertexTo, D3D12_RESOURCE_STATES indexFrom, D3D12_RESOURCE_STATES indexTo) const
    {
        if (!mPacket || !mLease.valid() || !list) return;
        D3D12_RESOURCE_BARRIER barriers[2]{};
        for (auto& barrier : barriers) barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barriers[0].Transition = {mView.vertexBuffer, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, vertexFrom, vertexTo};
        barriers[1].Transition = {mView.indexBuffer, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, indexFrom, indexTo};
        list->ResourceBarrier(2, barriers);
    }
public:
    NativeCopyGeometryBinding() = default;
    NativeCopyGeometryBinding(const NativeCopyGeometryBinding&) = delete;
    NativeCopyGeometryBinding& operator=(const NativeCopyGeometryBinding&) = delete;
    NativeCopyGeometryBinding(NativeCopyGeometryBinding&& other) noexcept
        : mPacket(std::exchange(other.mPacket, nullptr)), mView(std::exchange(other.mView, {})),
          mLease(std::exchange(other.mLease, {})), mExecutionPossible(std::exchange(other.mExecutionPossible, false)) {}
    NativeCopyGeometryBinding& operator=(NativeCopyGeometryBinding&& other) noexcept
    {
        if (this != &other)
        {
            abandon(); mPacket = std::exchange(other.mPacket, nullptr); mView = std::exchange(other.mView, {});
            mLease = std::exchange(other.mLease, {}); mExecutionPossible = std::exchange(other.mExecutionPossible, false);
        }
        return *this;
    }
    ~NativeCopyGeometryBinding() { abandon(); }
    HRESULT create(GrassGeometryCopyPacket& packet, const GrassSnapshot& source) noexcept
    {
        if (mPacket) return E_UNEXPECTED;
        NativeGeometryCopyView view;
        const auto hr = packet.view(source, view);
        if (hr != S_OK) return hr;
        const auto borrowed = packet.borrowBinding();
        if (borrowed != S_OK) return borrowed;
        mPacket = &packet; mView = view; return S_OK;
    }
    bool created() const noexcept { return mPacket != nullptr; }
    GrassGeometryCopyPacket* packet() const noexcept { return mPacket; }
    const NativeGeometryCopyView& view() const noexcept { return mView; }
    HRESULT acquire() noexcept
    {
        if (!mPacket || mLease.valid() || mExecutionPossible) return E_UNEXPECTED;
        NativeGeometryCopyView actual;
        const auto hr = mPacket->acquire(mLease, actual);
        if (hr != S_OK) return hr;
        if (actual.ticket.owner != mView.ticket.owner || actual.ticket.serial != mView.ticket.serial ||
            actual.vertexBuffer != mView.vertexBuffer || actual.indexBuffer != mView.indexBuffer)
        { (void)cancelUnsubmitted(); return E_UNEXPECTED; }
        mView = actual; return S_OK;
    }
    HRESULT cancelUnsubmitted() noexcept
    {
        if (mExecutionPossible) return E_UNEXPECTED;
        if (!mPacket || !mLease.valid()) return S_OK;
        const auto hr = mPacket->cancel(mLease);
        if (hr == S_OK) mLease = {};
        return hr;
    }
    void executionPossible() noexcept { if (mPacket) mExecutionPossible = true; }
    HRESULT sealSubmitted() noexcept
    {
        if (!mPacket) return S_OK;
        if (!mExecutionPossible || !mLease.valid()) return E_UNEXPECTED;
        const auto hr = mPacket->seal(mLease);
        if (hr != S_OK) { mPacket->poison(hr); return hr; }
        mLease = {}; mExecutionPossible = false; return S_OK;
    }
    void poison(HRESULT reason = E_FAIL) noexcept { if (mPacket) mPacket->poison(reason); }
    void beginReads(ID3D12GraphicsCommandList* list) const
    {
        transition(list, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER,
            D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_INDEX_BUFFER);
    }
    void endReads(ID3D12GraphicsCommandList* list) const
    {
        transition(list, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, D3D12_RESOURCE_STATE_COMMON,
            D3D12_RESOURCE_STATE_INDEX_BUFFER, D3D12_RESOURCE_STATE_COMMON);
    }
};

inline HRESULT GrassGeometryCopyPacket::createBinding(const GrassSnapshot& source,
    NativeCopyGeometryBinding& output) noexcept { return output.create(*this, source); }
}
