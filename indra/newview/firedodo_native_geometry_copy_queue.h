// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Independent immutable vertex/R32-index DEFAULT-buffer upload owner.
// No viewer integration, rendering, capability-registry changes or GL access.
// Single-threaded queue API; bounded slots/versions/bytes; no CPU fence waits.
#pragma once

#include "firedodo_native_completion.h"
#include "firedodo_native_fence_timeline.h"
#include "firedodo_native_geometry_snapshot.h"

#include <d3d12.h>
#include <wrl/client.h>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <utility>
#include <vector>

namespace firedodo_native
{
struct NativeGeometryCopyConfig
{
    std::uint64_t deviceEpoch = 1;
    std::uint32_t slotCount = 3;
    std::uint64_t uploadBytes = 36ull * 1024 * 1024;
    std::uint64_t destinationBytes = 128ull * 1024 * 1024;
    // Bounds live versions AND distinct resource high-watermarks in this epoch.
    std::size_t maxVersions = 32;
};

struct NativeGeometryCopyTicket
{
    std::uint64_t owner = 0, deviceEpoch = 0, serial = 0, resource = 0, revision = 0;
    bool valid() const noexcept
    {
        return owner && owner != completionInvalidValue && deviceEpoch &&
            deviceEpoch != completionInvalidValue && serial && serial != completionInvalidValue &&
            resource && resource != completionInvalidValue && revision && revision != completionInvalidValue;
    }
};

struct NativeGeometryCopyView
{
    NativeGeometryCopyTicket ticket{};
    ID3D12Resource* vertexBuffer = nullptr; // Borrow; acquire BEFORE recording use.
    ID3D12Resource* indexBuffer = nullptr;
    D3D12_VERTEX_BUFFER_VIEW vertexView{};
    D3D12_INDEX_BUFFER_VIEW indexView{};
    std::uint32_t vertexCount = 0, indexCount = 0, vertexStride = 0;
    CompletionPoint copyCompletion{};
};

struct NativeGeometryCopyLease
{
    std::uint64_t owner = 0, deviceEpoch = 0, versionSerial = 0, serial = 0;
    TimelineKey timeline{};
    bool valid() const noexcept
    {
        return owner && owner != completionInvalidValue && deviceEpoch &&
            deviceEpoch != completionInvalidValue && versionSerial && versionSerial != completionInvalidValue &&
            serial && serial != completionInvalidValue && timeline.valid() && timeline.deviceEpoch == deviceEpoch;
    }
};

// Attempted work is charged before ExecuteCommandLists, including uncertain
// Signal failure. Submitted work retains the existing accepted-completion bookkeeping.
// Payload is exact VB+IB bytes; it excludes resource-allocation alignment.
struct NativeGeometryCopySubmitReceipt
{
    unsigned attemptedJobs = 0, submittedJobs = 0;
    std::uint64_t attemptedPayloadBytes = 0, submittedPayloadBytes = 0;
};

struct NativeGeometryCopyTelemetry
{
    std::uint64_t uploadCapacityBytes = 0, uploadSlotCapacityBytes = 0;
    std::uint64_t uploadBytesInUse = 0, residentDestinationBytes = 0;
    std::uint64_t copySubmissions = 0, copyCompletions = 0, uploadSlotReuses = 0;
    std::uint64_t cancelledBeforeSubmit = 0, retiredVersions = 0;
    std::size_t liveVersions = 0, queuedJobs = 0, inFlightCopies = 0;
    std::size_t readyVersions = 0, consumerHolds = 0;
    bool poisoned = false, closing = false, actualCopyQueueType = false;
};

// Preserve internal owner/cache names while sharing the physical registry.
namespace geometry_copy_detail = fence_timeline_detail;

class NativeGeometryCopyQueue
{
    template<class T> using Com = Microsoft::WRL::ComPtr<T>;
    static constexpr std::size_t none = (std::numeric_limits<std::size_t>::max)();
    static constexpr std::size_t holdsPerVersion = 8;
    enum class SlotPhase { Free, Queued, Submitted };
    struct Slot
    {
        Com<ID3D12CommandAllocator> allocator;
        Com<ID3D12GraphicsCommandList> list;
        std::size_t version = none;
        std::uint64_t offset = 0, bytes = 0, submissionValue = 0, useCount = 0;
        SlotPhase phase = SlotPhase::Free;
    };
    struct Hold { NativeGeometryCopyLease lease{}; bool active = false; };
    struct Version
    {
        NativeGeometryCopyTicket ticket{};
        Com<ID3D12Resource> vertex, index;
        D3D12_VERTEX_BUFFER_VIEW vertexView{};
        D3D12_INDEX_BUFFER_VIEW indexView{};
        std::uint32_t vertexCount = 0, indexCount = 0;
        std::uint64_t vertexBytes = 0, indexBytes = 0, allocationBytes = 0;
        CompletionPoint copyCompletion{};
        CompletionSet requirements;
        std::array<Hold, holdsPerVersion> holds{};
        bool used = false, submitted = false, copied = false, retirementRequested = false;
    };
    struct ResourceRevision { std::uint64_t resource = 0, highestRevision = 0; };
    struct Consumer
    {
        TimelineKey key{};
        Com<ID3D12CommandQueue> queue;
        Com<ID3D12Fence> fence;
        Com<IUnknown> queueIdentity, fenceIdentity;
        geometry_copy_detail::FenceBinding binding;
        std::uint64_t issued = 0;
    };
    struct State
    {
        explicit State(const NativeGeometryCopyConfig& value) : config(value), progress(value.deviceEpoch) {}
        ~State() { if (upload && mapped) upload->Unmap(0, nullptr); }
        NativeGeometryCopyConfig config;
        CompletionProgress progress;
        std::uint64_t owner = 0, nextVersion = 1, nextLease = 1, issuedCopy = 0;
        std::uint64_t slotCapacity = 0, residentBytes = 0;
        std::uint64_t copySubmissions = 0, copyCompletions = 0, uploadSlotReuses = 0;
        std::uint64_t cancelledBeforeSubmit = 0, retiredVersions = 0;
        Com<ID3D12Device> device;
        Com<IUnknown> deviceIdentity;
        Com<ID3D12CommandQueue> queue;
        Com<ID3D12Fence> fence;
        Com<IUnknown> fenceIdentity;
        geometry_copy_detail::FenceBinding copyBinding;
        Com<ID3D12Resource> upload;
        std::uint8_t* mapped = nullptr;
        std::vector<Slot> slots;
        std::vector<Version> versions;
        std::vector<ResourceRevision> resources;
        std::array<Consumer, CompletionProgress::capacity - 1> consumers{};
        std::size_t consumerCount = 0;
        bool closing = false;
        HRESULT failure = S_OK; // First terminal HRESULT; never overwritten by later cleanup.
        TimelineKey copyKey() const noexcept { return {config.deviceEpoch, copyBinding.identity, QueueKind::Copy}; }
        HRESULT poison(HRESULT reason) noexcept
        {
            if (SUCCEEDED(failure)) failure = FAILED(reason) ? reason : E_FAIL;
            progress.poison();
            return failure;
        }
        HRESULT healthy() const noexcept { return progress.poisoned() ? failure : S_OK; }
        HRESULT observeFence(TimelineKey key, std::uint64_t completed) noexcept
        {
            // MAX is device-removal evidence, never a completion certificate.
            if (completed == completionInvalidValue)
            {
                const HRESULT removed = device->GetDeviceRemovedReason();
                return poison(FAILED(removed) ? removed : DXGI_ERROR_DEVICE_REMOVED);
            }
            return progress.observe(key, completed) == CompletionCheck::Ready ? S_OK : poison(E_FAIL);
        }
        bool sameDevice(ID3D12Device* other) const noexcept
        {
            if (!other) return false;
            Com<IUnknown> identity;
            return SUCCEEDED(other->QueryInterface(IID_PPV_ARGS(&identity))) && identity.Get() == deviceIdentity.Get();
        }
        Version* find(NativeGeometryCopyTicket ticket) noexcept
        {
            if (!ticket.valid() || ticket.owner != owner || ticket.deviceEpoch != config.deviceEpoch) return nullptr;
            for (auto& version : versions)
                if (version.used && version.ticket.serial == ticket.serial && version.ticket.resource == ticket.resource &&
                    version.ticket.revision == ticket.revision) return &version;
            return nullptr;
        }
        const Version* find(NativeGeometryCopyTicket ticket) const noexcept { return const_cast<State*>(this)->find(ticket); }
        Consumer* consumer(TimelineKey key) noexcept
        {
            for (std::size_t i = 0; i < consumerCount; ++i) if (consumers[i].key == key) return &consumers[i];
            return nullptr;
        }
        Hold* findHold(NativeGeometryCopyLease lease, Version*& version) noexcept
        {
            version = nullptr;
            if (!lease.valid() || lease.owner != owner || lease.deviceEpoch != config.deviceEpoch) return nullptr;
            for (auto& candidate : versions)
                if (candidate.used && candidate.ticket.serial == lease.versionSerial)
                    for (auto& hold : candidate.holds)
                        if (hold.active && hold.lease.serial == lease.serial && hold.lease.timeline == lease.timeline)
                        { version = &candidate; return &hold; }
            return nullptr;
        }
        static bool hasHolds(const Version& version) noexcept
        { for (const auto& hold : version.holds) if (hold.active) return true; return false; }
        void releaseVersion(Version& version) noexcept
        { residentBytes -= version.allocationBytes; version = Version{}; ++retiredVersions; }
        static void releaseSlot(Slot& slot) noexcept
        { slot.phase = SlotPhase::Free; slot.version = none; slot.bytes = slot.submissionValue = 0; }
        bool empty() const noexcept
        {
            for (const auto& version : versions) if (version.used) return false;
            for (const auto& slot : slots) if (slot.phase != SlotPhase::Free) return false;
            return true;
        }
        static void view(const Version& version, NativeGeometryCopyView& output) noexcept
        {
            output.ticket = version.ticket; output.vertexBuffer = version.vertex.Get(); output.indexBuffer = version.index.Get();
            output.vertexView = version.vertexView; output.indexView = version.indexView;
            output.vertexCount = version.vertexCount; output.indexCount = version.indexCount;
            output.vertexStride = version.vertexView.StrideInBytes; output.copyCompletion = version.copyCompletion;
        }
    };
    std::unique_ptr<State> mState;
    static D3D12_RESOURCE_DESC bufferDescription(std::uint64_t bytes) noexcept
    {
        D3D12_RESOURCE_DESC desc{}; desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = bytes; desc.Height = desc.DepthOrArraySize = desc.MipLevels = 1;
        desc.SampleDesc.Count = 1; desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR; return desc;
    }
public:
    NativeGeometryCopyQueue() = default;
    NativeGeometryCopyQueue(const NativeGeometryCopyQueue&) = delete;
    NativeGeometryCopyQueue& operator=(const NativeGeometryCopyQueue&) = delete;
    NativeGeometryCopyQueue(NativeGeometryCopyQueue&&) = delete;
    NativeGeometryCopyQueue& operator=(NativeGeometryCopyQueue&&) = delete;
    ~NativeGeometryCopyQueue()
    {
        // Explicit close is the sole teardown owner. Forgotten close, pending
        // work and poison all quarantine the ENTIRE State; no late GPU calls.
        if (mState) (void)mState.release();
    }

    HRESULT create(ID3D12Device* device, const NativeGeometryCopyConfig& config = {}) noexcept
    {
        if (mState) return E_UNEXPECTED;
        if (!device || !config.deviceEpoch || config.deviceEpoch == completionInvalidValue ||
            !config.slotCount || config.slotCount > 16 || !config.maxVersions || config.maxVersions > 256 ||
            !config.destinationBytes || config.destinationBytes == completionInvalidValue ||
            config.uploadBytes > (std::numeric_limits<SIZE_T>::max)()) return E_INVALIDARG;
        const auto capacity = (config.uploadBytes / config.slotCount) & ~std::uint64_t(255);
        if (capacity < 256) return E_INVALIDARG;
        try
        {
            auto state = std::make_unique<State>(config);
            state->owner = geometry_copy_detail::reserveIdentity();
            if (!state->owner) return HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW);
            state->device = device; state->slotCapacity = capacity;
            HRESULT hr = device->QueryInterface(IID_PPV_ARGS(&state->deviceIdentity));
            if (FAILED(hr)) return hr;
            D3D12_COMMAND_QUEUE_DESC queue{}; queue.Type = D3D12_COMMAND_LIST_TYPE_COPY;
            hr = device->CreateCommandQueue(&queue, IID_PPV_ARGS(&state->queue));
            if (FAILED(hr)) return hr;
            if (!state->queue || state->queue->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_COPY) return E_UNEXPECTED;
            hr = device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state->fence));
            if (SUCCEEDED(hr)) hr = state->fence->QueryInterface(IID_PPV_ARGS(&state->fenceIdentity));
            if (SUCCEEDED(hr)) hr = geometry_copy_detail::bindFence(state->fenceIdentity.Get(), state->copyBinding);
            if (FAILED(hr)) return hr;
            if (state->progress.registerTimeline(state->copyKey()) != CompletionCheck::Ready) return E_UNEXPECTED;
            D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_UPLOAD;
            const auto desc = bufferDescription(config.uploadBytes);
            hr = device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&state->upload));
            if (FAILED(hr)) return hr;
            void* mapped = nullptr; const D3D12_RANGE noRead{0, 0};
            hr = state->upload->Map(0, &noRead, &mapped);
            if (FAILED(hr) || !mapped) return FAILED(hr) ? hr : E_FAIL;
            state->mapped = static_cast<std::uint8_t*>(mapped);
            state->slots.resize(config.slotCount); state->versions.resize(config.maxVersions); state->resources.resize(config.maxVersions);
            for (std::size_t i = 0; i < state->slots.size(); ++i)
            {
                auto& slot = state->slots[i]; slot.offset = capacity * i;
                hr = device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_COPY, IID_PPV_ARGS(&slot.allocator));
                if (SUCCEEDED(hr)) hr = device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_COPY,
                    slot.allocator.Get(), nullptr, IID_PPV_ARGS(&slot.list));
                if (SUCCEEDED(hr)) hr = slot.list->Close();
                if (FAILED(hr)) return hr;
            }
            mState = std::move(state); return S_OK;
        }
        catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch (...) { return E_FAIL; }
    }

    TimelineKey copyTimeline() const noexcept { return mState ? mState->copyKey() : TimelineKey{}; }

    // Fresh zero fence, same device, exact queue kind, exclusive signal writer.
    // Returns a new fence-bound identity. Duplicate physical geometry-owner
    // registration is rejected across live owners, including a different epoch.
    HRESULT registerConsumerTimeline(QueueKind kind, ID3D12CommandQueue* queue,
        ID3D12Fence* fence, TimelineKey& output) noexcept
    {
        output = {};
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        if (FAILED(state.healthy())) return state.failure;
        if (state.closing) return E_ABORT;
        if ((kind != QueueKind::Direct && kind != QueueKind::Compute) || !queue || !fence) return E_INVALIDARG;
        const auto expected = kind == QueueKind::Direct ? D3D12_COMMAND_LIST_TYPE_DIRECT : D3D12_COMMAND_LIST_TYPE_COMPUTE;
        if (queue->GetDesc().Type != expected) return E_INVALIDARG;
        if (state.consumerCount == state.consumers.size()) return E_OUTOFMEMORY;
        Consumer candidate; Com<ID3D12Device> queueDevice, fenceDevice;
        HRESULT hr = queue->GetDevice(IID_PPV_ARGS(&queueDevice));
        if (SUCCEEDED(hr)) hr = fence->GetDevice(IID_PPV_ARGS(&fenceDevice));
        if (SUCCEEDED(hr)) hr = queue->QueryInterface(IID_PPV_ARGS(&candidate.queueIdentity));
        if (SUCCEEDED(hr)) hr = fence->QueryInterface(IID_PPV_ARGS(&candidate.fenceIdentity));
        if (FAILED(hr)) return hr;
        if (!state.sameDevice(queueDevice.Get()) || !state.sameDevice(fenceDevice.Get())) return E_INVALIDARG;
        // Shared-handle aliases need not have one canonical COM identity.
        // This owner supports only non-shared monitored fences with one writer.
        Com<ID3D12Fence1> creation;
        hr = fence->QueryInterface(IID_PPV_ARGS(&creation));
        if (FAILED(hr)) return hr;
        if (creation->GetCreationFlags() != D3D12_FENCE_FLAG_NONE) return DXGI_ERROR_UNSUPPORTED;
        const auto initial = fence->GetCompletedValue();
        if (initial == completionInvalidValue) return state.poison(DXGI_ERROR_DEVICE_REMOVED);
        if (initial) return E_INVALIDARG;
        hr = geometry_copy_detail::bindFence(candidate.fenceIdentity.Get(), candidate.binding);
        if (FAILED(hr)) return hr;
        candidate.key = {state.config.deviceEpoch, candidate.binding.identity, kind};
        if (state.progress.registerTimeline(candidate.key) != CompletionCheck::Ready) return E_UNEXPECTED;
        candidate.queue = queue; candidate.fence = fence;
        output = candidate.key; state.consumers[state.consumerCount++] = std::move(candidate); return S_OK;
    }

    // S_FALSE is bounded slot/version/identity/resident backpressure. This call
    // owns a staging copy before returning; no source reference is retained.
    HRESULT enqueue(const GeometrySnapshot& source, NativeGeometryCopyTicket& output) noexcept
    {
        output = {};
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        if (FAILED(state.healthy())) return state.failure;
        if (state.closing) return E_ABORT;
        if (source.validate() != GeometrySnapshotCheck::Ready) return E_INVALIDARG;
        if (source.totalBytes() > state.slotCapacity || source.vertexBytes() > UINT_MAX || source.indexBytes() > UINT_MAX)
            return E_INVALIDARG;
        ResourceRevision* identity = nullptr; ResourceRevision* emptyIdentity = nullptr;
        for (auto& resource : state.resources)
        {
            if (resource.resource == source.resource()) identity = &resource;
            if (!resource.resource && !emptyIdentity) emptyIdentity = &resource;
        }
        if (identity && source.revision() <= identity->highestRevision) return E_INVALIDARG;
        if (!identity && !emptyIdentity) return S_FALSE;
        Slot* slot = nullptr; std::size_t index = none;
        for (auto& candidate : state.slots) if (candidate.phase == SlotPhase::Free) { slot = &candidate; break; }
        for (std::size_t i = 0; i < state.versions.size(); ++i) if (!state.versions[i].used) { index = i; break; }
        if (!slot || index == none) return S_FALSE;
        if (state.nextVersion == completionInvalidValue) return HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW);
        const auto vertexDesc = bufferDescription(source.vertexBytes()), indexDesc = bufferDescription(source.indexBytes());
        const auto vertexAllocation = state.device->GetResourceAllocationInfo(0, 1, &vertexDesc);
        const auto indexAllocation = state.device->GetResourceAllocationInfo(0, 1, &indexDesc);
        if (!vertexAllocation.SizeInBytes || !indexAllocation.SizeInBytes || vertexAllocation.SizeInBytes == completionInvalidValue ||
            indexAllocation.SizeInBytes > completionInvalidValue - vertexAllocation.SizeInBytes) return state.poison(E_FAIL);
        const auto allocated = vertexAllocation.SizeInBytes + indexAllocation.SizeInBytes;
        if (allocated > state.config.destinationBytes) return E_OUTOFMEMORY;
        if (allocated > state.config.destinationBytes - state.residentBytes) return S_FALSE;
        Com<ID3D12Resource> vertex, indices; D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        HRESULT hr = state.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &vertexDesc,
            D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&vertex));
        if (SUCCEEDED(hr)) hr = state.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &indexDesc,
            D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&indices));
        if (FAILED(hr))
        { const auto removed = state.device->GetDeviceRemovedReason(); return FAILED(removed) ? state.poison(removed) : hr; }
        std::memcpy(state.mapped + slot->offset, source.vertexData(), static_cast<std::size_t>(source.vertexBytes()));
        std::memcpy(state.mapped + slot->offset + source.vertexBytes(), source.indexData(), static_cast<std::size_t>(source.indexBytes()));
        auto& version = state.versions[index];
        version.ticket = {state.owner, state.config.deviceEpoch, state.nextVersion++, source.resource(), source.revision()};
        version.vertex = std::move(vertex); version.index = std::move(indices);
        version.vertexView = {version.vertex->GetGPUVirtualAddress(), static_cast<UINT>(source.vertexBytes()), source.vertexStride()};
        version.indexView = {version.index->GetGPUVirtualAddress(), static_cast<UINT>(source.indexBytes()), DXGI_FORMAT_R32_UINT};
        version.vertexCount = source.vertexCount(); version.indexCount = source.indexCount();
        version.vertexBytes = source.vertexBytes(); version.indexBytes = source.indexBytes(); version.allocationBytes = allocated;
        version.used = true; state.residentBytes += allocated;
        slot->version = index; slot->bytes = source.totalBytes(); slot->phase = SlotPhase::Queued;
        if (slot->useCount++) ++state.uploadSlotReuses;
        if (!identity) identity = emptyIdentity;
        *identity = {source.resource(), source.revision()}; output = version.ticket; return S_OK;
    }

    HRESULT submitPending(unsigned maximumJobs = 1) noexcept
    {
        // Preserve the legacy zero-invalid contract and failure ordering.
        if (!maximumJobs)
        {
            if (!mState) return E_UNEXPECTED;
            if (FAILED(mState->healthy())) return mState->failure;
            return mState->closing ? E_ABORT : E_INVALIDARG;
        }
        NativeGeometryCopySubmitReceipt ignored;
        return submitPendingBounded(maximumJobs, completionInvalidValue, ignored);
    }

    HRESULT submitPendingBounded(unsigned maximumJobs, std::uint64_t maximumPayloadBytes,
        NativeGeometryCopySubmitReceipt& output) noexcept
    {
        output = {};
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        if (FAILED(state.healthy())) return state.failure;
        if (state.closing) return E_ABORT;
        if (!maximumJobs || !maximumPayloadBytes) return S_FALSE;
        for (auto& slot : state.slots)
        {
            if (slot.phase != SlotPhase::Queued) continue;
            // Submit the existing queue's physical slot-order prefix. Never
            // bypass an unaffordable queued job to execute newly staged work.
            if (output.attemptedJobs == maximumJobs ||
                slot.bytes > maximumPayloadBytes - output.attemptedPayloadBytes) break;
            if (state.issuedCopy == completionInvalidValue - 1) return state.poison(HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW));
            auto& version = state.versions[slot.version];
            HRESULT hr = slot.allocator->Reset();
            if (SUCCEEDED(hr)) hr = slot.list->Reset(slot.allocator.Get(), nullptr);
            if (FAILED(hr)) return state.poison(hr);
            slot.list->CopyBufferRegion(version.vertex.Get(), 0, state.upload.Get(), slot.offset, version.vertexBytes);
            slot.list->CopyBufferRegion(version.index.Get(), 0, state.upload.Get(), slot.offset + version.vertexBytes, version.indexBytes);
            // COMMON buffers promote to COPY_DEST and decay to COMMON at this
            // COPY ExecuteCommandLists boundary. Consumers use read-only states.
            hr = slot.list->Close();
            if (FAILED(hr)) return state.poison(hr);
            const CompletionPoint point{state.copyKey(), state.issuedCopy + 1};
            if (version.requirements.add(point) != CompletionCheck::Ready) return state.poison(E_UNEXPECTED);
            version.copyCompletion = point; version.submitted = true;
            slot.submissionValue = point.value; slot.phase = SlotPhase::Submitted;
            ++output.attemptedJobs; output.attemptedPayloadBytes += slot.bytes;
            ID3D12CommandList* lists[]{slot.list.Get()}; state.queue->ExecuteCommandLists(1, lists);
            hr = state.queue->Signal(state.fence.Get(), point.value);
            if (FAILED(hr)) return state.poison(hr);
            if (state.progress.recordSubmission(point) != CompletionCheck::Ready) return state.poison(E_UNEXPECTED);
            state.issuedCopy = point.value; ++state.copySubmissions;
            ++output.submittedJobs; output.submittedPayloadBytes += slot.bytes;
        }
        return output.submittedJobs ? S_OK : S_FALSE;
    }

    HRESULT poll() noexcept
    {
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        if (FAILED(state.healthy())) return state.failure;
        const HRESULT copyObserved = state.observeFence(state.copyKey(), state.fence->GetCompletedValue());
        if (FAILED(copyObserved)) return copyObserved;
        for (std::size_t i = 0; i < state.consumerCount; ++i)
        {
            const HRESULT observed = state.observeFence(state.consumers[i].key, state.consumers[i].fence->GetCompletedValue());
            if (FAILED(observed)) return observed;
        }
        for (auto& slot : state.slots)
        {
            if (slot.phase != SlotPhase::Submitted) continue;
            CompletionSet required;
            if (required.add({state.copyKey(), slot.submissionValue}) != CompletionCheck::Ready) return state.poison(E_UNEXPECTED);
            if (!state.progress.isComplete(required)) continue;
            state.versions[slot.version].copied = true; State::releaseSlot(slot); ++state.copyCompletions;
        }
        for (auto& version : state.versions)
            if (version.used && version.retirementRequested && !State::hasHolds(version) && state.progress.isComplete(version.requirements))
                state.releaseVersion(version);
        return S_OK;
    }

    HRESULT ready(NativeGeometryCopyTicket ticket, NativeGeometryCopyView& output) const noexcept
    {
        output = {};
        if (!mState) return E_UNEXPECTED;
        const auto& state = *mState;
        if (FAILED(state.healthy())) return state.failure;
        const auto* version = state.find(ticket);
        if (!version) return E_INVALIDARG;
        if (state.closing || version->retirementRequested || !version->copied) return S_FALSE;
        State::view(*version, output); return S_OK;
    }
    HRESULT latestReady(std::uint64_t resource, NativeGeometryCopyView& output) const noexcept
    {
        output = {};
        if (!mState) return E_UNEXPECTED;
        const auto& state = *mState;
        if (FAILED(state.healthy())) return state.failure;
        if (!resource || resource == completionInvalidValue) return E_INVALIDARG;
        if (state.closing) return S_FALSE;
        const Version* selected = nullptr;
        for (const auto& version : state.versions)
            if (version.used && version.ticket.resource == resource && version.copied && !version.retirementRequested &&
                (!selected || version.ticket.revision > selected->ticket.revision)) selected = &version;
        if (!selected) return S_FALSE;
        State::view(*selected, output); return S_OK;
    }

    // READ-only use. Acquire BEFORE recording use; retain through every Execute.
    // Caller owns legal states/cross-consumer ordering, returning to COMMON.
    // seal follows all uses on the registered queue. Never cancel after Execute:
    // uncertain execution requires poison, not inferred completion or release.
    HRESULT acquire(NativeGeometryCopyTicket ticket, TimelineKey key, NativeGeometryCopyLease& lease,
        NativeGeometryCopyView& output) noexcept
    {
        lease = {}; output = {};
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        const auto hr = ready(ticket, output);
        if (hr != S_OK) return hr;
        auto* version = state.find(ticket);
        if (!version || !state.consumer(key)) { output = {}; return E_INVALIDARG; }
        if (state.nextLease == completionInvalidValue) { output = {}; return E_OUTOFMEMORY; }
        for (auto& hold : version->holds) if (!hold.active)
        {
            lease = {state.owner, state.config.deviceEpoch, ticket.serial, state.nextLease++, key};
            hold.lease = lease; hold.active = true; return S_OK;
        }
        output = {}; return S_FALSE;
    }
    HRESULT seal(NativeGeometryCopyLease lease, CompletionPoint& output) noexcept
    {
        output = {};
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        if (FAILED(state.healthy())) return state.failure;
        Version* version = nullptr; auto* hold = state.findHold(lease, version); auto* consumer = state.consumer(lease.timeline);
        if (!hold || !version || !consumer) return E_INVALIDARG;
        if (consumer->issued == completionInvalidValue - 1) return state.poison(HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW));
        const CompletionPoint point{consumer->key, consumer->issued + 1};
        CompletionSet candidate = version->requirements;
        if (candidate.add(point) != CompletionCheck::Ready) return state.poison(E_UNEXPECTED);
        const auto hr = consumer->queue->Signal(consumer->fence.Get(), point.value);
        if (FAILED(hr)) return state.poison(hr);
        if (state.progress.recordSubmission(point) != CompletionCheck::Ready) return state.poison(E_UNEXPECTED);
        consumer->issued = point.value; version->requirements = candidate; hold->active = false; output = point; return S_OK;
    }
    HRESULT cancel(NativeGeometryCopyLease lease) noexcept
    {
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        if (FAILED(state.healthy())) return state.failure;
        Version* version = nullptr; auto* hold = state.findHold(lease, version);
        if (!hold || !version) return E_INVALIDARG;
        hold->active = false; return S_OK;
    }
    HRESULT retire(NativeGeometryCopyTicket ticket) noexcept
    {
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        if (FAILED(state.healthy())) return state.failure;
        auto* version = state.find(ticket);
        if (!version) return E_INVALIDARG;
        version->retirementRequested = true;
        if (!version->submitted)
        {
            const auto index = static_cast<std::size_t>(version - state.versions.data());
            for (auto& slot : state.slots) if (slot.phase == SlotPhase::Queued && slot.version == index) State::releaseSlot(slot);
            ++state.cancelledBeforeSubmit;
        }
        if (!State::hasHolds(*version) && state.progress.isComplete(version->requirements)) { state.releaseVersion(*version); return S_OK; }
        return S_FALSE;
    }
    HRESULT cancel(NativeGeometryCopyTicket ticket) noexcept { return retire(ticket); }
    // S_OK for a healthy/absent owner; otherwise the first terminal cause.
    HRESULT failureReason() const noexcept { return mState ? mState->healthy() : S_OK; }

    void poisonUncertainSubmission(HRESULT reason = E_FAIL) noexcept { if (mState) (void)mState->poison(reason); }
    HRESULT closeNonBlocking() noexcept
    {
        if (!mState) return S_OK;
        auto& state = *mState; state.closing = true;
        if (FAILED(state.healthy())) return state.failure;
        for (auto& slot : state.slots) if (slot.phase == SlotPhase::Queued)
        {
            auto& version = state.versions[slot.version]; State::releaseSlot(slot); state.releaseVersion(version); ++state.cancelledBeforeSubmit;
        }
        for (auto& version : state.versions) if (version.used) version.retirementRequested = true;
        const auto hr = poll();
        if (FAILED(hr)) return hr;
        if (!state.empty()) return S_FALSE;
        mState.reset(); return S_OK;
    }
    NativeGeometryCopyTelemetry telemetry() const noexcept
    {
        NativeGeometryCopyTelemetry output{};
        if (!mState) return output;
        const auto& state = *mState;
        output.uploadCapacityBytes = state.config.uploadBytes; output.uploadSlotCapacityBytes = state.slotCapacity;
        output.residentDestinationBytes = state.residentBytes;
        output.copySubmissions = state.copySubmissions; output.copyCompletions = state.copyCompletions;
        output.uploadSlotReuses = state.uploadSlotReuses; output.cancelledBeforeSubmit = state.cancelledBeforeSubmit;
        output.retiredVersions = state.retiredVersions; output.poisoned = state.progress.poisoned(); output.closing = state.closing;
        output.actualCopyQueueType = state.queue && state.queue->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_COPY;
        for (const auto& slot : state.slots)
        {
            if (slot.phase != SlotPhase::Free) output.uploadBytesInUse += slot.bytes;
            if (slot.phase == SlotPhase::Queued) ++output.queuedJobs;
            if (slot.phase == SlotPhase::Submitted) ++output.inFlightCopies;
        }
        for (const auto& version : state.versions) if (version.used)
        {
            ++output.liveVersions;
            if (version.copied && !version.retirementRequested && !state.closing && !state.progress.poisoned()) ++output.readyVersions;
            for (const auto& hold : version.holds) if (hold.active) ++output.consumerHolds;
        }
        return output;
    }
#if defined(FIREDODO_GEOMETRY_COPY_TEST_HOOKS)
    // Borrow solely to install a separate test gate; never signal owner fences.
    ID3D12CommandQueue* copyQueueForTesting() const noexcept { return mState ? mState->queue.Get() : nullptr; }
#endif
};
}
