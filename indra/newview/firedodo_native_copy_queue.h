// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Bounded, single-threaded immutable 2D texture upload owner. No viewer/GL/NGX
// integration, geometry upload, GPU mip generation, rendering or presentation.
// enqueueTexture copies CPU bytes into owned persistent staging; submitPending
// performs COPY work. Publication requires observed COPY completion, while
// destination retirement also requires every declared DIRECT/COMPUTE consumer.
// Normal APIs never wait, sleep, drain, or reset an in-flight allocator.
#pragma once

#include "firedodo_native_completion.h"
#include "firedodo_native_fence_timeline.h"
#include "firedodo_render_backend.h"
#include "firedodo_native_sky_sampler.h"
#include "firedodo_native_sky_texture.h"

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
#include <vector>

namespace firedodo_native
{
struct NativeCopyQueueConfig
{
    std::uint64_t deviceEpoch = 1;
    std::uint32_t slotCount = 3;
    std::uint64_t uploadBytes = 64ull * 1024 * 1024;
    std::uint64_t destinationBytes = 256ull * 1024 * 1024;
    // Bounds BOTH simultaneously live versions and distinct resource identities
    // in this owner epoch. Identity high-watermarks survive version retirement.
    std::size_t maxVersions = 32;
};

struct NativeCopyTextureTicket
{
    std::uint64_t owner = 0, deviceEpoch = 0, serial = 0, resource = 0, revision = 0;
    bool valid() const noexcept
    {
        return owner && owner != completionInvalidValue && deviceEpoch &&
            deviceEpoch != completionInvalidValue && serial &&
            serial != completionInvalidValue && resource && revision;
    }
};

struct NativeCopyTextureView
{
    NativeCopyTextureTicket ticket{};
    ID3D12Resource* texture = nullptr; // Borrow, never a GPU-use permission.
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    CompletionPoint copyCompletion{};
};

struct NativeCopyConsumerLease
{
    std::uint64_t owner = 0, deviceEpoch = 0, versionSerial = 0, serial = 0;
    TimelineKey timeline{};
    bool valid() const noexcept
    {
        return owner && owner != completionInvalidValue && deviceEpoch &&
            deviceEpoch != completionInvalidValue && versionSerial &&
            serial && serial != completionInvalidValue && timeline.valid() &&
            timeline.deviceEpoch == deviceEpoch;
    }
};

// Lifetime protection only. A pin is NEVER permission to record a GPU read.
// Only successful promotion produces an exclusive consumer read lease.
struct NativeCopyTexturePin
{
    std::uint64_t owner = 0, deviceEpoch = 0, versionSerial = 0, serial = 0;
    TimelineKey timeline{};
    bool valid() const noexcept
    {
        return owner && owner != completionInvalidValue && deviceEpoch &&
            deviceEpoch != completionInvalidValue && versionSerial && serial &&
            serial != completionInvalidValue && timeline.valid() && timeline.deviceEpoch == deviceEpoch;
    }
};

struct NativeCopyQueueCapabilities
{
    bool texture2D = false;
    bool cpuProvidedMipChains = false;
    bool linearRGBA8 = false, sRGBA8 = false, linearRGBA32F = false;
    bool geometry = false, gpuMipGeneration = false, nativeScene = false, present = false;
};

struct NativeCopyQueueTelemetry
{
    std::uint64_t uploadCapacityBytes = 0, uploadSlotCapacityBytes = 0;
    std::uint64_t uploadBytesInUse = 0, residentDestinationBytes = 0;
    std::uint64_t copySubmissions = 0, copyCompletions = 0, uploadSlotReuses = 0;
    std::uint64_t cancelledBeforeSubmit = 0, retiredVersions = 0;
    std::size_t liveVersions = 0, queuedJobs = 0, inFlightCopies = 0;
    std::size_t readyVersions = 0, consumerHolds = 0;
    std::size_t sourcePins = 0, exclusiveReads = 0, registeredConsumers = 0;
    bool poisoned = false, closing = false, actualCopyQueueType = false;
};

namespace copy_queue_detail
{
// Trivial process-lifetime state. Saturation never recycles an old owner ID.
inline std::atomic<std::uint64_t> nextOwner{1};
inline std::uint64_t reserveOwner() noexcept
{
    auto value = nextOwner.load(std::memory_order_relaxed);
    while (value && value != completionInvalidValue)
    {
        if (nextOwner.compare_exchange_weak(value, value + 1,
            std::memory_order_relaxed, std::memory_order_relaxed)) return value;
    }
    return 0;
}
}

class NativeCopyQueue
{
    template<class T> using Com = Microsoft::WRL::ComPtr<T>;
    static constexpr std::size_t maxMips = 14;
    static constexpr std::size_t holdsPerVersion = 8;
    static constexpr std::size_t noVersion = (std::numeric_limits<std::size_t>::max)();
    enum class SlotPhase { Free, Queued, Submitted };

    struct Slot
    {
        Com<ID3D12CommandAllocator> allocator;
        Com<ID3D12GraphicsCommandList> list;
        std::array<D3D12_PLACED_SUBRESOURCE_FOOTPRINT, maxMips> footprints{};
        std::size_t version = noVersion;
        std::uint64_t offset = 0, bytes = 0, submissionValue = 0, useCount = 0;
        UINT mipCount = 0;
        SlotPhase phase = SlotPhase::Free;
    };

    struct Hold
    {
        enum class Kind { Read, Pin, ExclusiveRead };
        NativeCopyConsumerLease lease{};
        bool active = false;
        Kind kind = Kind::Read;
    };

    struct Version
    {
        NativeCopyTextureTicket ticket{};
        Com<ID3D12Resource> texture;
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        CompletionPoint copyCompletion{};
        CompletionSet requirements;
        std::array<Hold, holdsPerVersion> holds{};
        std::uint64_t allocationBytes = 0;
        std::uint64_t exclusiveIntentSerial = 0;
        CompletionPoint exclusiveCompletion{};
        bool used = false, submitted = false, copied = false, retirementRequested = false;
    };

    struct ResourceRevision
    {
        std::uint64_t resource = 0, highestRevision = 0;
    };

    struct ConsumerTimeline
    {
        TimelineKey key{};
        Com<ID3D12CommandQueue> queue;
        Com<ID3D12Fence> fence;
        Com<IUnknown> queueIdentity, fenceIdentity;
        fence_timeline_detail::FenceBinding binding; // Reset before strong identities.
        std::uint64_t issued = 0;
    };

    struct State
    {
        explicit State(const NativeCopyQueueConfig& configValue)
            : config(configValue), progress(configValue.deviceEpoch) {}
        ~State()
        {
            if (upload && mapped) upload->Unmap(0, nullptr);
        }
        NativeCopyQueueConfig config;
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
        fence_timeline_detail::FenceBinding copyBinding;
        Com<ID3D12Resource> upload;
        std::uint8_t* mapped = nullptr;
        std::vector<Slot> slots;
        std::vector<Version> versions;
        std::vector<ResourceRevision> resources;
        std::array<ConsumerTimeline, CompletionProgress::capacity - 1> consumers{};
        std::size_t consumerCount = 0;
        NativeCopyQueueCapabilities capabilities;
        bool closing = false;
        HRESULT failure = S_OK; // First terminal HRESULT; never overwritten by later cleanup.

        TimelineKey copyKey() const noexcept
        {
            return {config.deviceEpoch, copyBinding.identity, QueueKind::Copy};
        }
        HRESULT poison(HRESULT reason = E_FAIL) noexcept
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
            if (!other || !deviceIdentity) return false;
            Com<IUnknown> identity;
            return SUCCEEDED(other->QueryInterface(IID_PPV_ARGS(&identity))) &&
                identity.Get() == deviceIdentity.Get();
        }
        Version* find(NativeCopyTextureTicket ticket) noexcept
        {
            if (!ticket.valid() || ticket.owner != owner || ticket.deviceEpoch != config.deviceEpoch)
                return nullptr;
            for (auto& version : versions)
                if (version.used && version.ticket.serial == ticket.serial &&
                    version.ticket.resource == ticket.resource && version.ticket.revision == ticket.revision)
                    return &version;
            return nullptr;
        }
        const Version* find(NativeCopyTextureTicket ticket) const noexcept
        {
            return const_cast<State*>(this)->find(ticket);
        }
        ConsumerTimeline* consumer(TimelineKey key) noexcept
        {
            for (std::size_t i = 0; i < consumerCount; ++i)
                if (consumers[i].key == key) return &consumers[i];
            return nullptr;
        }
        Hold* findHold(NativeCopyConsumerLease lease, Version*& version) noexcept
        {
            version = nullptr;
            if (!lease.valid() || lease.owner != owner || lease.deviceEpoch != config.deviceEpoch)
                return nullptr;
            for (auto& candidate : versions)
            {
                if (!candidate.used || candidate.ticket.serial != lease.versionSerial) continue;
                for (auto& hold : candidate.holds)
                    if (hold.active && hold.lease.serial == lease.serial &&
                        hold.lease.timeline == lease.timeline)
                    {
                        version = &candidate;
                        return &hold;
                    }
            }
            return nullptr;
        }
        static bool hasHolds(const Version& version) noexcept
        {
            for (const auto& hold : version.holds) if (hold.active) return true;
            return false;
        }
        Hold* findPin(NativeCopyTexturePin pin, Version*& version) noexcept
        {
            NativeCopyConsumerLease key{pin.owner, pin.deviceEpoch, pin.versionSerial, pin.serial, pin.timeline};
            auto* hold = findHold(key, version);
            return hold && hold->kind == Hold::Kind::Pin ? hold : nullptr;
        }
        bool exclusivePending(const Version& version) const noexcept
        {
            if (!version.exclusiveCompletion.valid()) return false;
            CompletionSet required;
            return required.add(version.exclusiveCompletion) != CompletionCheck::Ready || !progress.isComplete(required);
        }
        bool exclusiveBlocked(const Version& version) const noexcept
        { return version.exclusiveIntentSerial || exclusivePending(version); }
        void releaseVersion(Version& version) noexcept
        {
            residentBytes -= version.allocationBytes;
            version = Version{};
            ++retiredVersions;
        }
        void releaseQueuedSlot(Slot& slot) noexcept
        {
            slot.phase = SlotPhase::Free;
            slot.version = noVersion;
            slot.bytes = slot.submissionValue = 0;
            slot.mipCount = 0;
        }
        bool empty() const noexcept
        {
            for (const auto& version : versions) if (version.used) return false;
            for (const auto& slot : slots) if (slot.phase != SlotPhase::Free) return false;
            return true;
        }
        static void view(const Version& version, NativeCopyTextureView& output) noexcept
        {
            output.ticket = version.ticket;
            output.texture = version.texture.Get();
            output.srv = version.srv;
            output.copyCompletion = version.copyCompletion;
        }
    };

    std::unique_ptr<State> mState;

    static DXGI_FORMAT format(SkyTextureFormat value) noexcept
    {
        return value == SkyTextureFormat::LinearRGBA8 ? DXGI_FORMAT_R8G8B8A8_UNORM :
            value == SkyTextureFormat::SRGBA8 ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB :
            value == SkyTextureFormat::LinearRGBA32F ? DXGI_FORMAT_R32G32B32A32_FLOAT : DXGI_FORMAT_UNKNOWN;
    }
    static bool supports(ID3D12Device* device, DXGI_FORMAT value) noexcept
    {
        D3D12_FEATURE_DATA_FORMAT_SUPPORT support{};
        support.Format = value;
        const auto required = D3D12_FORMAT_SUPPORT1_TEXTURE2D | D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE;
        return SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &support, sizeof(support))) &&
            (support.Support1 & required) == required;
    }

public:
    NativeCopyQueue() = default;
    NativeCopyQueue(const NativeCopyQueue&) = delete;
    NativeCopyQueue& operator=(const NativeCopyQueue&) = delete;
    NativeCopyQueue(NativeCopyQueue&&) = delete;
    NativeCopyQueue& operator=(NativeCopyQueue&&) = delete;
    ~NativeCopyQueue()
    {
        // No GPU API, waiting, logging, or late runtime cleanup in this destructor.
        // A forgotten close with retained versions, or poison, quarantines the
        // ENTIRE state (including queues, fences, mapped arena and allocators).
        if (mState && (mState->progress.poisoned() || !mState->empty())) (void)mState.release();
    }

    HRESULT create(ID3D12Device* device, const NativeCopyQueueConfig& config = {}) noexcept
    {
        if (mState) return E_UNEXPECTED;
        if (!device || !config.deviceEpoch || config.deviceEpoch == completionInvalidValue ||
            !config.slotCount || config.slotCount > 16 || !config.maxVersions || config.maxVersions > 256 ||
            !config.destinationBytes || config.uploadBytes > (std::numeric_limits<SIZE_T>::max)())
            return E_INVALIDARG;
        const std::uint64_t slotCapacity = (config.uploadBytes / config.slotCount) & ~std::uint64_t(511);
        if (slotCapacity < 512) return E_INVALIDARG;
        try
        {
            auto state = std::make_unique<State>(config);
            state->owner = copy_queue_detail::reserveOwner();
            if (!state->owner) return HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW);
            state->slotCapacity = slotCapacity;
            state->device = device;
            HRESULT hr = device->QueryInterface(IID_PPV_ARGS(&state->deviceIdentity));
            if (FAILED(hr)) return hr;
            state->capabilities.linearRGBA8 = supports(device, DXGI_FORMAT_R8G8B8A8_UNORM);
            state->capabilities.sRGBA8 = supports(device, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
            state->capabilities.linearRGBA32F = supports(device, DXGI_FORMAT_R32G32B32A32_FLOAT);
            state->capabilities.texture2D = state->capabilities.linearRGBA8 ||
                state->capabilities.sRGBA8 || state->capabilities.linearRGBA32F;
            if (!state->capabilities.texture2D) return DXGI_ERROR_UNSUPPORTED;
            state->capabilities.cpuProvidedMipChains = true;
            D3D12_COMMAND_QUEUE_DESC queue{};
            queue.Type = D3D12_COMMAND_LIST_TYPE_COPY;
            hr = device->CreateCommandQueue(&queue, IID_PPV_ARGS(&state->queue));
            if (FAILED(hr)) return hr;
            if (!state->queue || state->queue->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_COPY) return E_UNEXPECTED;
            hr = device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state->fence));
            if (SUCCEEDED(hr)) hr = state->fence.As(&state->fenceIdentity);
            if (SUCCEEDED(hr)) hr = fence_timeline_detail::bindFence(state->fenceIdentity.Get(), state->copyBinding);
            if (FAILED(hr)) return hr;
            if (state->progress.registerTimeline(state->copyKey()) != CompletionCheck::Ready) return E_UNEXPECTED;
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_UPLOAD;
            D3D12_RESOURCE_DESC buffer{};
            buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            buffer.Width = config.uploadBytes;
            buffer.Height = buffer.DepthOrArraySize = buffer.MipLevels = 1;
            buffer.SampleDesc.Count = 1;
            buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            hr = device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer,
                D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&state->upload));
            if (FAILED(hr)) return hr;
            void* mapped = nullptr;
            const D3D12_RANGE noRead{0, 0};
            hr = state->upload->Map(0, &noRead, &mapped);
            if (FAILED(hr) || !mapped) return FAILED(hr) ? hr : E_FAIL;
            state->mapped = static_cast<std::uint8_t*>(mapped);
            state->slots.resize(config.slotCount);
            state->versions.resize(config.maxVersions);
            state->resources.resize(config.maxVersions);
            for (std::size_t index = 0; index < state->slots.size(); ++index)
            {
                auto& slot = state->slots[index];
                slot.offset = slotCapacity * index;
                hr = device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_COPY, IID_PPV_ARGS(&slot.allocator));
                if (FAILED(hr)) return hr;
                hr = device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_COPY,
                    slot.allocator.Get(), nullptr, IID_PPV_ARGS(&slot.list));
                if (FAILED(hr)) return hr;
                hr = slot.list->Close();
                if (FAILED(hr)) return hr;
            }
            mState = std::move(state);
            return S_OK;
        }
        catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch (...) { return E_FAIL; }
    }

    NativeCopyQueueCapabilities capabilities() const noexcept
    {
        return mState ? mState->capabilities : NativeCopyQueueCapabilities{};
    }
    firedodo_render::BackendRecord backendRecord() const noexcept
    {
        firedodo_render::BackendRecord output{};
        if (!mState || mState->closing || mState->progress.poisoned()) return output;
        const auto& state = *mState;
        output.key = {state.owner, state.config.deviceEpoch, firedodo_render::BackendKind::D3D12};
        output.capabilities.features = firedodo_render::AsyncTextureUpload | firedodo_render::CompleteCpuMipChain;
        const auto usage = firedodo_render::CopyDestination | firedodo_render::ShaderSample;
        output.capabilities.formatUsage[static_cast<std::size_t>(firedodo_render::TextureFormat::RGBA8Linear)] =
            state.capabilities.linearRGBA8 ? usage : 0u;
        output.capabilities.formatUsage[static_cast<std::size_t>(firedodo_render::TextureFormat::RGBA8Srgb)] =
            state.capabilities.sRGBA8 ? usage : 0u;
        output.capabilities.formatUsage[static_cast<std::size_t>(firedodo_render::TextureFormat::RGBA32Float)] =
            state.capabilities.linearRGBA32F ? usage : 0u;
        output.capabilities.limits = {8192, static_cast<std::uint32_t>(maxMips), state.slotCapacity};
        return output;
    }
    bool supportsFormat(SkyTextureFormat value) const noexcept
    {
        const auto caps = capabilities();
        return value == SkyTextureFormat::LinearRGBA8 ? caps.linearRGBA8 :
            value == SkyTextureFormat::SRGBA8 ? caps.sRGBA8 :
            value == SkyTextureFormat::LinearRGBA32F ? caps.linearRGBA32F : false;
    }

    // S_FALSE: bounded slot/resident/version/identity backpressure. No hidden
    // pending queue. A payload larger than one fixed arena partition is rejected.
    // CPU rows are copied now; no borrowed source pointer survives this call.
    TimelineKey copyTimeline() const noexcept { return mState ? mState->copyKey() : TimelineKey{}; }
    // Borrow only for queue dependencies/diagnostics. Submission and this
    // owner's completion-fence signaling remain exclusively owner-controlled.
    ID3D12CommandQueue* copyQueue() const noexcept { return mState ? mState->queue.Get() : nullptr; }

    HRESULT enqueueTexture(const SkyTextureSnapshot& source, NativeCopyTextureTicket& output) noexcept
    {
        output = {};
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        if (FAILED(state.healthy())) return state.failure;
        if (state.closing) return E_ABORT;
        if (source.validate() != SkyTextureCheck::Ready) return E_INVALIDARG;
        if (!supportsFormat(source.format)) return DXGI_ERROR_UNSUPPORTED;
        ResourceRevision* identity = nullptr;
        ResourceRevision* emptyIdentity = nullptr;
        for (auto& resource : state.resources)
        {
            if (resource.resource == source.resource) identity = &resource;
            if (!resource.resource && !emptyIdentity) emptyIdentity = &resource;
        }
        if (identity && source.revision <= identity->highestRevision) return E_INVALIDARG;
        if (!identity && !emptyIdentity) return S_FALSE;
        Slot* slot = nullptr;
        std::size_t versionIndex = noVersion;
        for (auto& candidate : state.slots)
            if (candidate.phase == SlotPhase::Free) { slot = &candidate; break; }
        for (std::size_t i = 0; i < state.versions.size(); ++i)
            if (!state.versions[i].used) { versionIndex = i; break; }
        if (!slot || versionIndex == noVersion) return S_FALSE;
        if (state.nextVersion == completionInvalidValue) return HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW);
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = source.mips[0].width;
        desc.Height = source.mips[0].height;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = static_cast<UINT16>(source.mips.size());
        desc.Format = format(source.format);
        desc.SampleDesc.Count = 1;
        std::array<D3D12_PLACED_SUBRESOURCE_FOOTPRINT, maxMips> footprints{};
        std::array<UINT, maxMips> rows{};
        std::array<UINT64, maxMips> rowBytes{};
        UINT64 bytes = 0;
        state.device->GetCopyableFootprints(&desc, 0, desc.MipLevels, 0,
            footprints.data(), rows.data(), rowBytes.data(), &bytes);
        if (!bytes || bytes == completionInvalidValue || bytes > state.slotCapacity) return E_INVALIDARG;
        const auto allocation = state.device->GetResourceAllocationInfo(0, 1, &desc);
        if (!allocation.SizeInBytes || allocation.SizeInBytes == completionInvalidValue)
            return state.poison(E_FAIL);
        if (allocation.SizeInBytes > state.config.destinationBytes) return E_OUTOFMEMORY;
        if (allocation.SizeInBytes > state.config.destinationBytes - state.residentBytes) return S_FALSE;
        const UINT64 pixelBytes = source.format == SkyTextureFormat::LinearRGBA32F ? 16u : 4u;
        for (std::size_t i = 0; i < source.mips.size(); ++i)
        {
            const auto& mip = source.mips[i];
            const auto& footprint = footprints[i];
            const UINT64 row = static_cast<UINT64>(mip.width) * pixelBytes;
            if (rows[i] != mip.height || rowBytes[i] != row || footprint.Footprint.Depth != 1 ||
                footprint.Footprint.RowPitch < row || footprint.Offset > bytes ||
                row > bytes - footprint.Offset ||
                static_cast<UINT64>(mip.height - 1) * footprint.Footprint.RowPitch > bytes - footprint.Offset - row)
                return state.poison(E_UNEXPECTED);
        }
        Com<ID3D12Resource> texture;
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        HRESULT hr = state.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE,
            &desc, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&texture));
        if (FAILED(hr))
        {
            const HRESULT removed = state.device->GetDeviceRemovedReason();
            return FAILED(removed) ? state.poison(removed) : hr;
        }
        for (std::size_t i = 0; i < source.mips.size(); ++i)
        {
            const auto& mip = source.mips[i];
            auto& footprint = footprints[i];
            const auto row = static_cast<std::size_t>(rowBytes[i]);
            for (UINT y = 0; y < mip.height; ++y)
                std::memcpy(state.mapped + slot->offset + footprint.Offset +
                    static_cast<UINT64>(y) * footprint.Footprint.RowPitch,
                    mip.bytes.data() + static_cast<std::size_t>(y) * row, row);
            footprint.Offset += slot->offset;
        }
        auto& version = state.versions[versionIndex];
        version.ticket = {state.owner, state.config.deviceEpoch, state.nextVersion++, source.resource, source.revision};
        version.texture = std::move(texture);
        version.srv.Format = desc.Format;
        version.srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        version.srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        version.srv.Texture2D.MipLevels = desc.MipLevels;
        version.allocationBytes = allocation.SizeInBytes;
        version.used = true;
        state.residentBytes += allocation.SizeInBytes;
        slot->version = versionIndex;
        slot->bytes = bytes;
        slot->footprints = footprints;
        slot->mipCount = desc.MipLevels;
        slot->phase = SlotPhase::Queued;
        if (slot->useCount++) ++state.uploadSlotReuses;
        if (!identity) identity = emptyIdentity;
        *identity = {source.resource, source.revision};
        output = version.ticket;
        return S_OK;
    }

    HRESULT submitPending(unsigned maximumJobs = (std::numeric_limits<unsigned>::max)()) noexcept
    {
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        if (FAILED(state.healthy())) return state.failure;
        if (state.closing) return E_ABORT;
        if (!maximumJobs) return E_INVALIDARG;
        unsigned submitted = 0;
        for (auto& slot : state.slots)
        {
            if (slot.phase != SlotPhase::Queued || submitted == maximumJobs) continue;
            if (state.issuedCopy == completionInvalidValue - 1)
                return state.poison(HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW));
            auto& version = state.versions[slot.version];
            HRESULT hr = slot.allocator->Reset();
            if (SUCCEEDED(hr)) hr = slot.list->Reset(slot.allocator.Get(), nullptr);
            if (FAILED(hr)) return state.poison(hr);
            for (UINT level = 0; level < slot.mipCount; ++level)
            {
                D3D12_TEXTURE_COPY_LOCATION from{}, to{};
                from.pResource = state.upload.Get();
                from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                from.PlacedFootprint = slot.footprints[level];
                to.pResource = version.texture.Get();
                to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                to.SubresourceIndex = level;
                slot.list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
            }
            // New COMMON textures promote to COPY_DEST. At completion of this
            // COPY ExecuteCommandLists operation they decay back to COMMON.
            hr = slot.list->Close();
            if (FAILED(hr)) return state.poison(hr);
            const CompletionPoint point{state.copyKey(), state.issuedCopy + 1};
            if (version.requirements.add(point) != CompletionCheck::Ready) return state.poison(E_UNEXPECTED);
            version.copyCompletion = point;
            version.submitted = true;
            slot.submissionValue = point.value;
            slot.phase = SlotPhase::Submitted; // Includes uncertain Execute/Signal outcomes.
            ID3D12CommandList* lists[]{slot.list.Get()};
            state.queue->ExecuteCommandLists(1, lists);
            hr = state.queue->Signal(state.fence.Get(), point.value);
            if (FAILED(hr)) return state.poison(hr);
            if (state.progress.recordSubmission(point) != CompletionCheck::Ready) return state.poison(E_UNEXPECTED);
            state.issuedCopy = point.value;
            ++state.copySubmissions;
            ++submitted;
        }
        return submitted ? S_OK : S_FALSE;
    }

    // Samples the exact registered fences. Unknown/reversed/beyond-issued or
    // removed evidence poisons this owner before ANY resources are reclaimed.
    HRESULT poll() noexcept
    {
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        if (FAILED(state.healthy())) return state.failure;
        const HRESULT copyObserved = state.observeFence(state.copyKey(), state.fence->GetCompletedValue());
        if (FAILED(copyObserved)) return copyObserved;
        for (std::size_t i = 0; i < state.consumerCount; ++i)
        {
            auto& consumer = state.consumers[i];
            const HRESULT observed = state.observeFence(consumer.key, consumer.fence->GetCompletedValue());
            if (FAILED(observed)) return observed;
        }
        for (auto& slot : state.slots)
        {
            if (slot.phase != SlotPhase::Submitted) continue;
            CompletionSet copy;
            if (copy.add({state.copyKey(), slot.submissionValue}) != CompletionCheck::Ready)
                return state.poison(E_UNEXPECTED);
            if (!state.progress.isComplete(copy)) continue;
            auto& version = state.versions[slot.version];
            version.copied = true;
            state.releaseQueuedSlot(slot);
            ++state.copyCompletions;
        }
        for (auto& version : state.versions)
            if (version.used && version.retirementRequested && !State::hasHolds(version) &&
                state.progress.isComplete(version.requirements))
                state.releaseVersion(version);
        return S_OK;
    }

    HRESULT ready(NativeCopyTextureTicket ticket, NativeCopyTextureView& output) const noexcept
    {
        output = {};
        if (!mState) return E_UNEXPECTED;
        const auto& state = *mState;
        if (FAILED(state.healthy())) return state.failure;
        const auto* version = state.find(ticket);
        if (!version) return E_INVALIDARG;
        if (state.closing || version->retirementRequested || !version->copied) return S_FALSE;
        State::view(*version, output);
        return S_OK;
    }

    HRESULT latestReady(std::uint64_t resource, NativeCopyTextureView& output) const noexcept
    {
        output = {};
        if (!mState) return E_UNEXPECTED;
        const auto& state = *mState;
        if (FAILED(state.healthy())) return state.failure;
        if (!resource) return E_INVALIDARG;
        if (state.closing) return S_FALSE;
        const Version* latest = nullptr;
        for (const auto& version : state.versions)
            if (version.used && version.ticket.resource == resource && version.copied &&
                !version.retirementRequested && (!latest || version.ticket.revision > latest->ticket.revision))
                latest = &version;
        if (!latest) return S_FALSE;
        State::view(*latest, output);
        return S_OK;
    }

    // The supplied fence must start at zero and be EXCLUSIVELY signaled by
    // seal(), on this exact queue. External CPU/GPU signals or fence rebinding
    // invalidate this owner's evidence. Use a separate gate fence for tests.
    // Fresh zero fence, same device, exact queue kind, exclusive signal writer.
    // Returned identity is minted from the physical fence; callers supply no ID.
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
        ConsumerTimeline candidate; Com<ID3D12Device> queueDevice, fenceDevice;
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
        if (initial == completionInvalidValue) return state.observeFence({}, initial);
        if (initial) return E_INVALIDARG;
        hr = fence_timeline_detail::bindFence(candidate.fenceIdentity.Get(), candidate.binding);
        if (FAILED(hr)) return hr;
        candidate.key = {state.config.deviceEpoch, candidate.binding.identity, kind};
        if (state.progress.registerTimeline(candidate.key) != CompletionCheck::Ready) return E_UNEXPECTED;
        candidate.queue = queue; candidate.fence = fence;
        output = candidate.key; state.consumers[state.consumerCount++] = std::move(candidate); return S_OK;
    }

    // This pilot grants READ-only consumers. The first consumer sees COMMON;
    // callers own legal read-state transitions and cross-consumer ordering and
    // must finish in COMMON. No copy-back/write/aliasing or mip-generation use.
    // Call BEFORE recording/submitting any use of the borrowed resource. A live
    // unsealed lease prevents retirement. seal() must follow every consumer list;
    // cancel(lease) is legal only while NONE of those lists has been executed.
    HRESULT acquire(NativeCopyTextureTicket ticket, TimelineKey timeline,
        NativeCopyConsumerLease& lease, NativeCopyTextureView& output) noexcept
    {
        lease = {};
        output = {};
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        const HRESULT checked = ready(ticket, output);
        if (checked != S_OK) return checked;
        if (!state.consumer(timeline)) { output = {}; return E_INVALIDARG; }
        auto* version = state.find(ticket);
        if (!version) { output = {}; return E_INVALIDARG; }
        if (state.exclusiveBlocked(*version)) { output = {}; return S_FALSE; }
        if (state.nextLease == completionInvalidValue) { output = {}; return E_OUTOFMEMORY; }
        for (auto& hold : version->holds)
            if (!hold.active)
            {
                lease = {state.owner, state.config.deviceEpoch, ticket.serial, state.nextLease++, timeline};
                hold.lease = lease;
                hold.active = true;
                hold.kind = Hold::Kind::Read;
                return S_OK;
            }
        output = {};
        return S_FALSE;
    }

    HRESULT pin(NativeCopyTextureTicket ticket, TimelineKey timeline,
        NativeCopyTexturePin& outputPin, NativeCopyTextureView& output) noexcept
    {
        output = {};
        if (!mState) return E_UNEXPECTED;
        if (outputPin.valid()) return E_INVALIDARG;
        auto& state = *mState;
        const HRESULT checked = ready(ticket, output);
        if (checked != S_OK) return checked;
        if (timeline.kind != QueueKind::Compute || !state.consumer(timeline))
        { output = {}; return E_INVALIDARG; }
        auto* version = state.find(ticket);
        if (!version) { output = {}; return E_INVALIDARG; }
        if (state.nextLease == completionInvalidValue) { output = {}; return E_OUTOFMEMORY; }
        for (auto& hold : version->holds)
            if (!hold.active)
            {
                const auto serial = state.nextLease++;
                hold.lease = {state.owner, state.config.deviceEpoch, ticket.serial, serial, timeline};
                hold.active = true; hold.kind = Hold::Kind::Pin;
                outputPin = {state.owner, state.config.deviceEpoch, ticket.serial, serial, timeline};
                return S_OK;
            }
        output = {}; return S_FALSE;
    }

    HRESULT promotePinToExclusiveRead(NativeCopyTexturePin& pin,
        NativeCopyConsumerLease& lease, NativeCopyTextureView& output) noexcept
    {
        lease = {}; output = {};
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        if (FAILED(state.healthy())) return state.failure;
        if (state.closing) return E_ABORT;
        Version* version = nullptr;
        auto* hold = state.findPin(pin, version);
        if (!hold || !version || pin.timeline.kind != QueueKind::Compute) return E_INVALIDARG;
        if (version->exclusiveIntentSerial && version->exclusiveIntentSerial != pin.serial) return S_FALSE;
        // Intent prevents new regular reads while prior readers drain. Other
        // neutral pins do not block promotion and never authorize GPU access.
        version->exclusiveIntentSerial = pin.serial;
        const HRESULT observed = poll();
        if (FAILED(observed)) return observed;
        for (const auto& other : version->holds)
            if (other.active && other.kind != Hold::Kind::Pin) return S_FALSE;
        if (!state.progress.isComplete(version->requirements)) return S_FALSE;
        // findPin authenticated this physical version BEFORE retirement. N+1
        // may have retired it since; the existing pin still owns exact N.
        hold->kind = Hold::Kind::ExclusiveRead;
        lease = hold->lease; State::view(*version, output); pin = {};
        return S_OK;
    }

    HRESULT cancel(NativeCopyTexturePin& pin) noexcept
    {
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        if (FAILED(state.healthy())) return state.failure;
        Version* version = nullptr;
        auto* hold = state.findPin(pin, version);
        if (!hold || !version) return E_INVALIDARG;
        if (version->exclusiveIntentSerial == pin.serial) version->exclusiveIntentSerial = 0;
        hold->active = false; pin = {};
        return S_OK;
    }

    HRESULT seal(NativeCopyConsumerLease lease, CompletionPoint& actualSignal) noexcept
    {
        actualSignal = {};
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        if (FAILED(state.healthy())) return state.failure;
        Version* version = nullptr;
        auto* hold = state.findHold(lease, version);
        auto* consumer = state.consumer(lease.timeline);
        if (!hold || !version || !consumer || hold->kind == Hold::Kind::Pin) return E_INVALIDARG;
        if (consumer->issued == completionInvalidValue - 1)
            return state.poison(HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW));
        const CompletionPoint point{consumer->key, consumer->issued + 1};
        CompletionSet candidate = version->requirements;
        if (candidate.add(point) != CompletionCheck::Ready) return state.poison(E_UNEXPECTED);
        // Caller has already submitted every use covered by this lease on the
        // registered queue. A failure may follow real execution: retain all.
        HRESULT hr = consumer->queue->Signal(consumer->fence.Get(), point.value);
        if (FAILED(hr)) return state.poison(hr);
        if (state.progress.recordSubmission(point) != CompletionCheck::Ready) return state.poison(E_UNEXPECTED);
        consumer->issued = point.value;
        version->requirements = candidate;
        if (hold->kind == Hold::Kind::ExclusiveRead)
        {
            version->exclusiveCompletion = point;
            version->exclusiveIntentSerial = 0;
        }
        hold->active = false;
        actualSignal = point;
        return S_OK;
    }

    HRESULT cancel(NativeCopyConsumerLease lease) noexcept
    {
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        if (FAILED(state.healthy())) return state.failure;
        Version* version = nullptr;
        auto* hold = state.findHold(lease, version);
        if (!hold || !version || hold->kind == Hold::Kind::Pin) return E_INVALIDARG;
        if (hold->kind == Hold::Kind::ExclusiveRead && version->exclusiveIntentSerial == lease.serial)
            version->exclusiveIntentSerial = 0;
        hold->active = false; // Contract: no external Execute has occurred.
        return S_OK;
    }

    HRESULT retire(NativeCopyTextureTicket ticket) noexcept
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
            for (auto& slot : state.slots)
                if (slot.phase == SlotPhase::Queued && slot.version == index) state.releaseQueuedSlot(slot);
            ++state.cancelledBeforeSubmit;
        }
        if (!State::hasHolds(*version) && state.progress.isComplete(version->requirements))
        {
            state.releaseVersion(*version);
            return S_OK;
        }
        return S_FALSE;
    }
    HRESULT cancel(NativeCopyTextureTicket ticket) noexcept { return retire(ticket); }

    // For uncertain external Execute before seal(): caller MUST poison instead
    // of canceling its lease. Poison never becomes a release authorization.
    // S_OK for a healthy/absent owner; otherwise the first terminal cause.
    HRESULT failureReason() const noexcept { return mState ? mState->healthy() : S_OK; }

    void poisonUncertainSubmission(HRESULT reason = E_FAIL) noexcept
    {
        if (mState) (void)mState->poison(reason);
    }

    HRESULT closeNonBlocking() noexcept
    {
        if (!mState) return S_OK;
        auto& state = *mState;
        state.closing = true;
        if (FAILED(state.healthy())) return state.failure;
        for (auto& slot : state.slots)
            if (slot.phase == SlotPhase::Queued)
            {
                auto& version = state.versions[slot.version];
                state.releaseQueuedSlot(slot);
                state.releaseVersion(version); // Never submitted or acquired.
                ++state.cancelledBeforeSubmit;
            }
        for (auto& version : state.versions) if (version.used) version.retirementRequested = true;
        const HRESULT hr = poll();
        if (FAILED(hr)) return hr;
        if (!state.empty()) return S_FALSE;
        mState.reset();
        return S_OK;
    }

    NativeCopyQueueTelemetry telemetry() const noexcept
    {
        NativeCopyQueueTelemetry output{};
        if (!mState) return output;
        const auto& state = *mState;
        output.uploadCapacityBytes = state.config.uploadBytes;
        output.uploadSlotCapacityBytes = state.slotCapacity;
        output.residentDestinationBytes = state.residentBytes;
        output.copySubmissions = state.copySubmissions;
        output.copyCompletions = state.copyCompletions;
        output.uploadSlotReuses = state.uploadSlotReuses;
        output.cancelledBeforeSubmit = state.cancelledBeforeSubmit;
        output.retiredVersions = state.retiredVersions;
        output.poisoned = state.progress.poisoned();
        output.closing = state.closing;
        output.registeredConsumers = state.consumerCount;
        output.actualCopyQueueType = state.queue && state.queue->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_COPY;
        for (const auto& slot : state.slots)
        {
            if (slot.phase != SlotPhase::Free) output.uploadBytesInUse += slot.bytes;
            if (slot.phase == SlotPhase::Queued) ++output.queuedJobs;
            if (slot.phase == SlotPhase::Submitted) ++output.inFlightCopies;
        }
        for (const auto& version : state.versions)
        {
            if (!version.used) continue;
            ++output.liveVersions;
            if (version.copied && !version.retirementRequested && !state.closing && !state.progress.poisoned())
                ++output.readyVersions;
            bool exclusive = state.exclusivePending(version);
            for (const auto& hold : version.holds) if (hold.active)
            {
                ++output.consumerHolds;
                if (hold.kind == Hold::Kind::Pin) ++output.sourcePins;
                if (hold.kind == Hold::Kind::ExclusiveRead) exclusive = true;
            }
            if (exclusive) ++output.exclusiveReads;
        }
        return output;
    }
};
}
