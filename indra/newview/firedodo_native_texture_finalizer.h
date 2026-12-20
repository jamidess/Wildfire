// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Bounded COPY -> COMPUTE texture producer. No viewer or implicit GPU waits.
// The source COPY lease remains READ-only; conversion writes a distinct UAV.
#pragma once
#include "firedodo_native_copy_queue.h"
#include "firedodo_native_published_copy_source.h"
#include "firedodo_native_finalized_texture.h"
#include "firedodo_native_texture_mip_policy.h"
#include "firedodo_native_derived_memo_policy.h"
#include <d3dcompiler.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

namespace firedodo_native
{
struct NativeTextureFinalizerConfig
{
    NativeCopyQueueConfig sourceCopy{};
    std::size_t maxJobs = 2, maxLiveOutputs = 4;
    std::uint64_t maxOutputBytes = 64ull * 1024 * 1024;
};

struct NativeTextureFinalizerTelemetry
{
    NativeCopyQueueTelemetry copy{};
    NativeCopyQueueTelemetry sourceCopy{}; // External publication owner, never a private upload.
    std::uint64_t borrowedAdmissions = 0;
    bool borrowedSource = false, borrowedSession = false;
    std::uint64_t postSubmissions = 0, postCompletions = 0;
    // Dispatches in successfully sealed submissions, not uncertain work counts.
    std::uint64_t baseDispatches = 0, mipDispatches = 0;
    std::uint64_t cancelledBeforePost = 0, cancelledAfterPost = 0;
    std::uint64_t outputBytes = 0, outputPeakBytes = 0;
    std::size_t liveJobs = 0, liveOutputs = 0;
    std::size_t memoRetainedOutputs = 0;
    std::uint64_t memoRetainedBytes = 0;
    bool closing = false, poisoned = false;
};

namespace texture_finalizer_detail
{
template<class T> using Com = Microsoft::WRL::ComPtr<T>;

inline void transition(ID3D12GraphicsCommandList* list, ID3D12Resource* resource,
    D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after,
    UINT subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES) noexcept
{
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {resource, subresource, before, after};
    list->ResourceBarrier(1, &barrier);
}

inline HRESULT createPipeline(ID3D12Device* device, Com<ID3D12RootSignature>& root,
    Com<ID3D12PipelineState>& pipeline) noexcept
{
    // One explicit level, no filtering, gamma transform, or generated mips.
    static const char source[] = R"(
Texture2D<float4> image : register(t0);
RWTexture2D<float4> result : register(u0);
[numthreads(8,8,1)] void main(uint3 id : SV_DispatchThreadID) {
    uint width, height; result.GetDimensions(width, height);
    if (id.x < width && id.y < height) result[id.xy] = image.Load(int3(id.xy, 0));
}
)";
    Com<ID3DBlob> shader, signature, error;
    HRESULT hr = D3DCompile(source, sizeof(source) - 1, "native-texture-finalizer",
        nullptr, nullptr, "main", "cs_5_0", D3DCOMPILE_ENABLE_STRICTNESS, 0, &shader, &error);
    if (FAILED(hr)) return hr;
    D3D12_DESCRIPTOR_RANGE ranges[2]{};
    ranges[0] = {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0};
    ranges[1] = {D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, 1};
    D3D12_ROOT_PARAMETER parameter{};
    parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameter.DescriptorTable = {2, ranges};
    parameter.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    D3D12_ROOT_SIGNATURE_DESC description{};
    description.NumParameters = 1;
    description.pParameters = &parameter;
    error.Reset();
    hr = D3D12SerializeRootSignature(&description, D3D_ROOT_SIGNATURE_VERSION_1, &signature, &error);
    if (FAILED(hr)) return hr;
    hr = device->CreateRootSignature(0, signature->GetBufferPointer(), signature->GetBufferSize(), IID_PPV_ARGS(&root));
    if (FAILED(hr)) return hr;
    D3D12_COMPUTE_PIPELINE_STATE_DESC state{};
    state.pRootSignature = root.Get();
    state.CS = {shader->GetBufferPointer(), shader->GetBufferSize()};
    return device->CreateComputePipelineState(&state, IID_PPV_ARGS(&pipeline));
}

inline HRESULT createAreaPipeline(ID3D12Device* device, ID3D12RootSignature* root,
    Com<ID3D12PipelineState>& pipeline) noexcept
{
    // Iterative area box, including odd edges. All interval endpoints/overlap
    // lengths are integer numerators; each axis is normalized before multiplying.
    // The policy bounds extents to 16384, so these products fit uint32.
    static const char source[] = R"(
Texture2D<float4> image : register(t0);
RWTexture2D<float4> result : register(u0);
[numthreads(8,8,1)] void main(uint3 id : SV_DispatchThreadID) {
    uint sw, sh, dw, dh;
    image.GetDimensions(sw, sh);
    result.GetDimensions(dw, dh);
    if (id.x >= dw || id.y >= dh) return;
    uint2 s = uint2(sw, sh), d = uint2(dw, dh);
    uint2 begin = id.xy * s, end = (id.xy + 1u) * s;
    uint2 first = begin / d, last = (end + d - 1u) / d;
    float4 value = float4(0, 0, 0, 0);
    for (uint y = first.y; y < last.y; ++y) {
        uint wy = min(end.y, (y + 1u) * dh) - max(begin.y, y * dh);
        float fy = float(wy) / float(sh);
        for (uint x = first.x; x < last.x; ++x) {
            uint wx = min(end.x, (x + 1u) * dw) - max(begin.x, x * dw);
            float fx = float(wx) / float(sw);
            value += image.Load(int3(x, y, 0)) * (fx * fy);
        }
    }
    result[id.xy] = value;
}
)";
    Com<ID3DBlob> shader, error;
    HRESULT hr = D3DCompile(source, sizeof(source) - 1, "native-texture-area-mips",
        nullptr, nullptr, "main", "cs_5_0", D3DCOMPILE_ENABLE_STRICTNESS, 0, &shader, &error);
    if (FAILED(hr)) return hr;
    D3D12_COMPUTE_PIPELINE_STATE_DESC state{};
    state.pRootSignature = root;
    state.CS = {shader->GetBufferPointer(), shader->GetBufferSize()};
    return device->CreateComputePipelineState(&state, IID_PPV_ARGS(&pipeline));
}
}

class NativeTextureFinalizer
{
    template<class T> using Com = Microsoft::WRL::ComPtr<T>;
    enum class Phase { Empty, CopyPending, PostPending, Ready, Failed, Cancelled };
    struct Job
    {
        NativeTextureFinalizeTicket ticket{};
        NativeCopyTextureTicket source{};
        NativePublishedCopySource publishedSource;
        bool borrowed = false;
        NativeCopyConsumerLease sourceRead{};
        CompletionPoint copyCompletion{}, postCompletion{};
        NativeTextureMipLayout layout{};
        std::shared_ptr<NativeFinalizedTexture::Data> output;
        Com<ID3D12DescriptorHeap> descriptors;
        Com<ID3D12CommandAllocator> allocator;
        Com<ID3D12GraphicsCommandList> list;
        Phase phase = Phase::Empty;
        HRESULT failure = S_OK;
        bool sourceRetiring = false, cancelRequested = false;
    };
    struct State
    {
        NativeTextureFinalizerConfig config;
        NativeCopyQueue copy;
        NativeCopyQueue* externalCopy = nullptr; // Cache and its queue outlive the active session.
        bool borrowedSession = false;
        // Cache-authenticated completed publications only, never a numeric
        // allowance supplied by a consumer. Strong refs also survive quarantine.
        std::array<NativeFinalizedTexture,16> memoRetained{};
        std::size_t memoRetainedCount = 0;
        std::uint64_t memoRetainedBytes = 0;
        struct OutputOrigin
        {
            std::weak_ptr<const NativeFinalizedTexture::Data> data;
            NativeDerivedMipMemoKey key{};
        };
        std::array<OutputOrigin,256> outputOrigins{}; // Existing public maxLiveOutputs bound.
        std::uint64_t borrowedAdmissions = 0;
        NativeCopyQueue& sourceCopy() noexcept { return externalCopy ? *externalCopy : copy; }
        Com<ID3D12Device> device;
        Com<IUnknown> deviceIdentity;
        Com<ID3D12CommandQueue> postQueue;
        Com<ID3D12Fence> postFence; // Only copy.seal() signals this fence.
        TimelineKey postTimeline{};
        Com<ID3D12RootSignature> root;
        Com<ID3D12PipelineState> pipeline;
        Com<ID3D12PipelineState> areaPipeline; // Lazy: SingleLevel needs no mip support/PSO.
        std::shared_ptr<finalized_texture_detail::BudgetLedger> budget;
        std::vector<Job> jobs;
        std::vector<std::uint64_t> sourceRevisions;
        std::uint64_t owner = 0, nextSerial = 1, issuedPost = 0, observedPost = 0;
        std::uint64_t postSubmissions = 0, postCompletions = 0;
        std::uint64_t baseDispatches = 0, mipDispatches = 0;
        std::uint64_t cancelledBeforePost = 0, cancelledAfterPost = 0;
        UINT descriptorIncrement = 0;
        HRESULT failure = S_OK;
        bool closing = false;

        HRESULT poison(HRESULT reason) noexcept
        {
            if (SUCCEEDED(failure)) failure = FAILED(reason) ? reason : E_FAIL;
            copy.poisonUncertainSubmission(failure);
            if (externalCopy) externalCopy->poisonUncertainSubmission(failure);
            return failure;
        }
        HRESULT apiFailure(HRESULT reason) noexcept
        {
            if (FAILED(failure)) return failure;
            if (externalCopy)
            {
                const auto sourceFailure = externalCopy->failureReason();
                if (FAILED(sourceFailure)) return poison(sourceFailure);
            }
            const HRESULT removed = device->GetDeviceRemovedReason();
            return FAILED(removed) ? poison(removed) : reason;
        }
        Job* find(NativeTextureFinalizeTicket ticket) noexcept
        {
            if (!ticket.valid() || ticket.owner != owner || ticket.deviceEpoch != config.sourceCopy.deviceEpoch)
                return nullptr;
            for (auto& job : jobs)
                if (job.phase != Phase::Empty && job.ticket.serial == ticket.serial &&
                    job.ticket.resource == ticket.resource && job.ticket.revision == ticket.revision) return &job;
            return nullptr;
        }
        bool hasJobs() const noexcept
        {
            for (const auto& job : jobs) if (job.phase != Phase::Empty) return true;
            return false;
        }
        HRESULT retireSource(Job& job) noexcept
        {
            if (!job.source.valid()) return S_OK;
            if (job.borrowed)
            {
                // Publication/eviction belongs ONLY to the external cache. A
                // successful seal already transferred our read to its fence.
                job.source = {}; job.sourceRetiring = false; return S_OK;
            }
            const HRESULT hr = copy.retire(job.source);
            if (hr == S_OK || (hr == E_INVALIDARG && job.sourceRetiring))
            { job.source = {}; job.sourceRetiring = false; return S_OK; }
            if (hr == S_FALSE) { job.sourceRetiring = true; return S_FALSE; }
            return poison(hr);
        }
        HRESULT cancelUnsubmitted(Job& job) noexcept
        {
            if (job.sourceRead.valid())
            {
                const HRESULT hr = sourceCopy().cancel(job.sourceRead);
                if (FAILED(hr)) return poison(hr);
                job.sourceRead = {};
                if (job.borrowed) job.publishedSource.completeRead();
            }
            if (job.borrowed)
            {
                const HRESULT cancelled = job.publishedSource.cancel();
                if (FAILED(cancelled)) return poison(cancelled);
            }
            const HRESULT hr = retireSource(job);
            if (FAILED(hr)) return hr;
            // No post Execute occurred, or poll observed its exact completion.
            // Destroy the command objects before dropping their resource/charge.
            job.list.Reset(); job.allocator.Reset(); job.descriptors.Reset(); job.output.reset();
            return hr;
        }
        HRESULT cancelJob(Job& job) noexcept
        {
            if (job.phase == Phase::PostPending)
            {
                if (!job.cancelRequested) ++cancelledAfterPost;
                job.cancelRequested = true;
                return S_FALSE;
            }
            if (!job.cancelRequested && job.phase != Phase::Ready) ++cancelledBeforePost;
            job.cancelRequested = true;
            job.phase = Phase::Cancelled;
            const HRESULT hr = cancelUnsubmitted(job);
            if (hr == S_OK) job = {};
            return hr;
        }
    };
    std::unique_ptr<State> mState;
    friend class NativeCopyTextureCache;
    bool matchesMemoSource(const NativeFinalizedTexture& token, const NativeDerivedMipMemoKey& key) const noexcept
    {
        if (!mState || !mState->externalCopy || !token.valid()) return false;
        for (const auto& origin : mState->outputOrigins)
        {
            const auto data = origin.data.lock();
            if (data && data == token.mData && origin.key == key) return true;
        }
        return false;
    }
    // Called only by the cache after its complete packet has passed exact
    // source validation. Opaque Data can only be minted by this producer; its
    // unique owner identifies the State and original budget ledger by construction.
    HRESULT replaceMemoRetention(const std::vector<NativeFinalizedTexture>& tokens) noexcept
    {
        if (!mState || !mState->externalCopy || !mState->borrowedSession) return E_UNEXPECTED;
        auto& state = *mState;
        if (FAILED(state.failure)) return state.failure;
        if (state.closing || tokens.empty() || tokens.size() > state.memoRetained.size()) return E_INVALIDARG;
        std::uint64_t bytes = 0;
        for (std::size_t i = 0; i < tokens.size(); ++i)
        {
            const auto& token = tokens[i]; const auto& info = token.info();
            if (!token.valid() || info.owner != state.owner || info.deviceEpoch != state.config.sourceCopy.deviceEpoch ||
                info.completion.timeline != state.postTimeline || token.mData->deviceIdentity.Get() != state.deviceIdentity.Get() ||
                info.allocationBytes > state.config.maxOutputBytes - bytes) return E_INVALIDARG;
            for (std::size_t j = 0; j < i; ++j) if (token.samePublication(tokens[j])) return E_INVALIDARG;
            bytes += info.allocationBytes;
        }
        const auto budget = state.budget->snapshot();
        if (budget.liveOutputs < tokens.size() || budget.residentBytes < bytes) return E_INVALIDARG;
        // All validation precedes fixed-size noexcept shared ownership updates.
        for (std::size_t i = 0; i < tokens.size(); ++i) state.memoRetained[i] = tokens[i];
        for (std::size_t i = tokens.size(); i < state.memoRetained.size(); ++i) state.memoRetained[i].reset();
        state.memoRetainedCount = tokens.size(); state.memoRetainedBytes = bytes;
        return S_OK;
    }
    HRESULT clearMemoRetention() noexcept
    {
        if (!mState) return S_OK;
        if (FAILED(mState->failure)) return mState->failure;
        for (auto& token : mState->memoRetained) token.reset();
        mState->memoRetainedCount = 0; mState->memoRetainedBytes = 0;
        return S_OK; // No query, wait, allocation or inferred GPU completion.
    }

    static bool formatSupported(ID3D12Device* device, DXGI_FORMAT format,
        UINT required1, UINT required2) noexcept
    {
        D3D12_FEATURE_DATA_FORMAT_SUPPORT support{};
        support.Format = format;
        return SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &support, sizeof(support))) &&
            (static_cast<UINT>(support.Support1) & required1) == required1 &&
            (static_cast<UINT>(support.Support2) & required2) == required2;
    }
    static HRESULT checkAreaSupport(State& state) noexcept
    {
        // Only the full-chain profile reads float mips. SingleLevel retains its
        // original create-time support requirements and conversion pipeline.
        const UINT usage = D3D12_FORMAT_SUPPORT1_MIP | D3D12_FORMAT_SUPPORT1_SHADER_LOAD;
        if (!formatSupported(state.device.Get(), DXGI_FORMAT_R32G32B32A32_FLOAT, usage, 0))
            return state.apiFailure(DXGI_ERROR_UNSUPPORTED);
        return S_OK;
    }
    static HRESULT ensureAreaPipeline(State& state) noexcept
    {
        if (state.areaPipeline) return S_OK;
        Com<ID3D12PipelineState> candidate;
        const HRESULT hr = texture_finalizer_detail::createAreaPipeline(
            state.device.Get(), state.root.Get(), candidate);
        if (FAILED(hr)) return state.apiFailure(hr);
        state.areaPipeline = std::move(candidate);
        return S_OK;
    }
    static HRESULT createJobObjects(State& state, Job& job, const D3D12_RESOURCE_DESC& description) noexcept
    {
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        HRESULT hr = state.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &description,
            D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&job.output->owned.resource));
        if (FAILED(hr)) return state.apiFailure(hr);
        D3D12_DESCRIPTOR_HEAP_DESC descriptors{};
        descriptors.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        descriptors.NumDescriptors = 2u * job.layout.count;
        descriptors.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr = state.device->CreateDescriptorHeap(&descriptors, IID_PPV_ARGS(&job.descriptors));
        if (SUCCEEDED(hr)) hr = state.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_COMPUTE,
            IID_PPV_ARGS(&job.allocator));
        if (SUCCEEDED(hr)) hr = state.device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_COMPUTE,
            job.allocator.Get(), state.pipeline.Get(), IID_PPV_ARGS(&job.list));
        if (SUCCEEDED(hr)) hr = job.list->Close();
        return FAILED(hr) ? state.apiFailure(hr) : S_OK;
    }
    static HRESULT submitPost(State& state, Job& job, const NativeCopyTextureView& input) noexcept
    {
        NativeCopyTextureView held;
        HRESULT hr = S_OK;
        if (job.borrowed)
        {
            hr = job.publishedSource.validateLogical();
            if (hr == S_OK) hr = job.publishedSource.promote(job.sourceRead, held);
        }
        else hr = state.copy.acquire(job.source, state.postTimeline, job.sourceRead, held);
        if (hr != S_OK)
        {
            const HRESULT child = state.sourceCopy().failureReason();
            if (FAILED(child)) return state.poison(child);
            if (job.borrowed && FAILED(hr))
            {
                job.failure = hr; job.phase = Phase::Failed;
                const HRESULT cancelled = state.cancelUnsubmitted(job);
                if (FAILED(cancelled)) return cancelled;
            }
            return hr;
        }
        if (held.texture != input.texture || held.copyCompletion.timeline != state.sourceCopy().copyTimeline() ||
            !held.copyCompletion.valid()) return state.poison(E_UNEXPECTED);
        job.copyCompletion = held.copyCompletion;
        auto cpu = job.descriptors->GetCPUDescriptorHandleForHeapStart();
        // Distinct immutable SRV/UAV pairs: a later descriptor write must not
        // retarget an earlier dispatch still pending in this same command list.
        for (UINT level = 0; level < job.layout.count; ++level)
        {
            if (!level) state.device->CreateShaderResourceView(held.texture, &held.srv, cpu);
            else
            {
                D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
                srv.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
                srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                srv.Texture2D.MostDetailedMip = level - 1;
                srv.Texture2D.MipLevels = 1;
                state.device->CreateShaderResourceView(job.output->owned.resource.Get(), &srv, cpu);
            }
            cpu.ptr += state.descriptorIncrement;
            D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
            uav.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
            uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            uav.Texture2D.MipSlice = level;
            state.device->CreateUnorderedAccessView(job.output->owned.resource.Get(), nullptr, &uav, cpu);
            cpu.ptr += state.descriptorIncrement;
        }
        hr = job.allocator->Reset();
        if (SUCCEEDED(hr)) hr = job.list->Reset(job.allocator.Get(), state.pipeline.Get());
        if (FAILED(hr))
        {
            hr = state.apiFailure(hr);
            if (FAILED(state.failure)) return hr;
            job.failure = hr; job.phase = Phase::Failed;
            const HRESULT cancelled = state.cancelUnsubmitted(job);
            return FAILED(cancelled) ? cancelled : hr;
        }
        auto* list = job.list.Get();
        texture_finalizer_detail::transition(list, held.texture, D3D12_RESOURCE_STATE_COMMON,
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        ID3D12DescriptorHeap* heaps[]{job.descriptors.Get()};
        list->SetDescriptorHeaps(1, heaps);
        list->SetComputeRootSignature(state.root.Get());
        if (job.output->info.mipMode == NativeTextureMipMode::SingleLevel)
        {
            texture_finalizer_detail::transition(list, job.output->owned.resource.Get(), D3D12_RESOURCE_STATE_COMMON,
                D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            list->SetComputeRootDescriptorTable(0, job.descriptors->GetGPUDescriptorHandleForHeapStart());
            list->Dispatch((job.output->info.width + 7u) / 8u, (job.output->info.height + 7u) / 8u, 1);
            texture_finalizer_detail::transition(list, job.output->owned.resource.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                D3D12_RESOURCE_STATE_COMMON);
        }
        else
        {
            for (UINT level = 0; level < job.layout.count; ++level)
            {
                texture_finalizer_detail::transition(list, job.output->owned.resource.Get(),
                    D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, level);
                if (level) list->SetPipelineState(state.areaPipeline.Get());
                auto gpu = job.descriptors->GetGPUDescriptorHandleForHeapStart();
                gpu.ptr += std::uint64_t(2) * level * state.descriptorIncrement;
                list->SetComputeRootDescriptorTable(0, gpu);
                const auto extent = job.layout.levels[level];
                list->Dispatch((extent.width + 7u) / 8u, (extent.height + 7u) / 8u, 1);
                // This transition orders the UAV writes before the next mip's
                // disjoint SRV reads. Never transition all mixed-state mips.
                texture_finalizer_detail::transition(list, job.output->owned.resource.Get(),
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, level);
            }
            for (UINT level = 0; level < job.layout.count; ++level)
                texture_finalizer_detail::transition(list, job.output->owned.resource.Get(),
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON, level);
        }
        texture_finalizer_detail::transition(list, held.texture, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_COMMON);
        hr = list->Close();
        if (FAILED(hr))
        {
            hr = state.apiFailure(hr);
            if (FAILED(state.failure)) return hr;
            job.failure = hr; job.phase = Phase::Failed;
            const HRESULT cancelled = state.cancelUnsubmitted(job);
            return FAILED(cancelled) ? cancelled : hr;
        }
        if (job.borrowed)
        {
            // Logical removal can arrive while CPU recording is in progress.
            // Once Execute starts, sealing is unconditional even after removal.
            hr = job.publishedSource.validateLogical();
            if (hr != S_OK)
            {
                const HRESULT child = state.sourceCopy().failureReason();
                if (FAILED(child)) return state.poison(child);
                job.failure = hr; job.phase = Phase::Failed;
                const HRESULT cancelled = state.cancelUnsubmitted(job);
                return FAILED(cancelled) ? cancelled : hr;
            }
        }
        // COPY readiness was observed BEFORE this Execute. The subsequent exact
        // COMPUTE point therefore proves COPY + conversion + final COMMON state.
        // Set the retention phase before any execution can become uncertain.
        job.phase = Phase::PostPending;
        ID3D12CommandList* lists[]{list};
        state.postQueue->ExecuteCommandLists(1, lists);
        hr = state.sourceCopy().seal(job.sourceRead, job.postCompletion);
        if (FAILED(hr)) return state.poison(hr);
        job.sourceRead = {};
        if (job.borrowed) job.publishedSource.completeRead();
        if (!job.postCompletion.valid() || job.postCompletion.timeline != state.postTimeline ||
            job.postCompletion.value <= state.issuedPost) return state.poison(E_UNEXPECTED);
        state.issuedPost = job.postCompletion.value;
        ++state.postSubmissions;
        ++state.baseDispatches;
        state.mipDispatches += job.layout.count - 1u;
        return S_OK;
    }

public:
    NativeTextureFinalizer() = default;
    NativeTextureFinalizer(const NativeTextureFinalizer&) = delete;
    NativeTextureFinalizer& operator=(const NativeTextureFinalizer&) = delete;
    ~NativeTextureFinalizer()
    {
        // Explicit close S_OK is the only normal destruction gate. No queries,
        // GPU calls or waiting here, including when a created owner looks idle.
        // Forgotten close retains the ENTIRE State and its allocation charges.
        if (mState) (void)mState.release();
    }

    HRESULT create(ID3D12Device* device, const NativeTextureFinalizerConfig& config = {}) noexcept
    {
        if (mState) return E_UNEXPECTED;
        if (!device || !config.maxJobs || config.maxJobs > 16 || config.maxJobs > config.maxLiveOutputs ||
            !config.maxLiveOutputs || config.maxLiveOutputs > 256 || !config.maxOutputBytes ||
            config.maxOutputBytes == completionInvalidValue || config.sourceCopy.maxVersions < config.maxJobs)
            return E_INVALIDARG;
        const UINT inputUsage = D3D12_FORMAT_SUPPORT1_TEXTURE2D | D3D12_FORMAT_SUPPORT1_SHADER_LOAD;
        const UINT outputUsage = D3D12_FORMAT_SUPPORT1_TEXTURE2D | D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE |
            D3D12_FORMAT_SUPPORT1_TYPED_UNORDERED_ACCESS_VIEW;
        if (!formatSupported(device, DXGI_FORMAT_R8G8B8A8_UNORM, inputUsage, 0) ||
            !formatSupported(device, DXGI_FORMAT_R32G32B32A32_FLOAT, outputUsage,
                D3D12_FORMAT_SUPPORT2_UAV_TYPED_STORE)) return DXGI_ERROR_UNSUPPORTED;
        try
        {
            auto state = std::make_unique<State>();
            state->config = config; state->device = device;
            state->owner = fence_timeline_detail::reserveIdentity();
            if (!state->owner) return HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW);
            HRESULT hr = device->QueryInterface(IID_PPV_ARGS(&state->deviceIdentity));
            if (FAILED(hr)) return hr;
            state->budget = std::make_shared<finalized_texture_detail::BudgetLedger>(
                config.maxOutputBytes, static_cast<std::uint32_t>(config.maxLiveOutputs));
            state->jobs.resize(config.maxJobs);
            state->sourceRevisions.resize(config.maxJobs, 0);
            hr = state->copy.create(device, config.sourceCopy);
            if (FAILED(hr)) return hr;
            D3D12_COMMAND_QUEUE_DESC queue{};
            queue.Type = D3D12_COMMAND_LIST_TYPE_COMPUTE;
            hr = device->CreateCommandQueue(&queue, IID_PPV_ARGS(&state->postQueue));
            if (SUCCEEDED(hr)) hr = device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state->postFence));
            if (SUCCEEDED(hr)) hr = state->copy.registerConsumerTimeline(QueueKind::Compute,
                state->postQueue.Get(), state->postFence.Get(), state->postTimeline);
            if (FAILED(hr)) return hr;
            hr = texture_finalizer_detail::createPipeline(device, state->root, state->pipeline);
            if (FAILED(hr)) return hr;
            state->descriptorIncrement = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            if (!state->descriptorIncrement) return E_UNEXPECTED;
            mState = std::move(state);
            return S_OK;
        }
        catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch (...) { return E_FAIL; }
    }

    // One persistent external-source producer per cache installation. Its
    // single COMPUTE fence is registered ONLY with the public COPY authority.
    HRESULT createBorrowed(ID3D12Device* device, NativeCopyQueue& sourceCopy,
        const NativeTextureFinalizerConfig& config = {}) noexcept
    {
        if (mState) return E_UNEXPECTED;
        if (!device || !config.maxJobs || config.maxJobs > 16 || config.maxJobs > config.maxLiveOutputs ||
            !config.maxLiveOutputs || config.maxLiveOutputs > 256 || !config.maxOutputBytes ||
            config.maxOutputBytes == completionInvalidValue ||
            !sourceCopy.copyTimeline().valid() ||
            sourceCopy.copyTimeline().deviceEpoch != config.sourceCopy.deviceEpoch) return E_INVALIDARG;
        const auto fail = [this](HRESULT reason) noexcept {
            if (!mState) return reason;
            const HRESULT child = mState->externalCopy->failureReason();
            if (FAILED(child)) return mState->poison(child);
            const HRESULT removed = mState->device->GetDeviceRemovedReason();
            if (FAILED(removed)) return mState->poison(removed);
            // No Execute and no successful registration precedes a failure.
            mState.reset(); return reason;
        };
        try
        {
            const HRESULT sourceHealth = sourceCopy.failureReason();
            if (FAILED(sourceHealth)) return sourceHealth;
            auto state = std::make_unique<State>();
            state->config = config; state->device = device; state->externalCopy = &sourceCopy;
            state->owner = fence_timeline_detail::reserveIdentity();
            if (!state->owner) return HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW);
            state->budget = std::make_shared<finalized_texture_detail::BudgetLedger>(
                config.maxOutputBytes, static_cast<std::uint32_t>(config.maxLiveOutputs));
            state->jobs.resize(config.maxJobs); state->sourceRevisions.resize(config.maxJobs, 0);
            mState = std::move(state);
            const UINT inputUsage = D3D12_FORMAT_SUPPORT1_TEXTURE2D | D3D12_FORMAT_SUPPORT1_SHADER_LOAD;
            const UINT outputUsage = D3D12_FORMAT_SUPPORT1_TEXTURE2D | D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE |
                D3D12_FORMAT_SUPPORT1_TYPED_UNORDERED_ACCESS_VIEW;
            if (!formatSupported(device, DXGI_FORMAT_R8G8B8A8_UNORM, inputUsage, 0) ||
                !formatSupported(device, DXGI_FORMAT_R32G32B32A32_FLOAT, outputUsage,
                    D3D12_FORMAT_SUPPORT2_UAV_TYPED_STORE)) return fail(DXGI_ERROR_UNSUPPORTED);
            HRESULT hr = device->QueryInterface(IID_PPV_ARGS(&mState->deviceIdentity));
            D3D12_COMMAND_QUEUE_DESC queue{}; queue.Type = D3D12_COMMAND_LIST_TYPE_COMPUTE;
            if (SUCCEEDED(hr)) hr = device->CreateCommandQueue(&queue, IID_PPV_ARGS(&mState->postQueue));
            if (SUCCEEDED(hr)) hr = device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&mState->postFence));
            if (SUCCEEDED(hr)) hr = texture_finalizer_detail::createPipeline(device, mState->root, mState->pipeline);
            if (FAILED(hr)) return fail(hr);
            mState->descriptorIncrement = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            if (!mState->descriptorIncrement) return fail(E_UNEXPECTED);
            // LAST fallible operation: retries before here cannot consume one
            // of the append-only public consumer slots. Nothing can fail after.
            hr = sourceCopy.registerConsumerTimeline(QueueKind::Compute, mState->postQueue.Get(),
                mState->postFence.Get(), mState->postTimeline);
            if (FAILED(hr)) return fail(hr);
            return S_OK;
        }
        catch (const std::bad_alloc&) { return fail(E_OUTOFMEMORY); }
        catch (...) { return fail(E_FAIL); }
    }
    NativeCopyQueue* borrowedCopyOwner() const noexcept { return mState ? mState->externalCopy : nullptr; }
    TimelineKey sourceConsumerTimeline() const noexcept { return mState ? mState->postTimeline : TimelineKey{}; }
    bool borrowedSessionActive() const noexcept { return mState && mState->borrowedSession; }
    HRESULT acquireBorrowedSession() noexcept
    {
        if (!mState || !mState->externalCopy) return E_UNEXPECTED;
        if (FAILED(mState->failure)) return mState->failure;
        if (mState->closing) return E_ABORT;
        if (mState->borrowedSession) return S_FALSE;
        mState->borrowedSession = true; return S_OK;
    }
    HRESULT releaseBorrowedSession() noexcept
    {
        if (!mState || !mState->externalCopy || !mState->borrowedSession) return E_UNEXPECTED;
        const HRESULT hr = poll(); if (FAILED(hr)) return hr;
        const auto held = mState->budget->snapshot();
        if (!nativeDerivedMemoCanRelease(held.liveOutputs, held.residentBytes,
            mState->memoRetainedCount, mState->memoRetainedBytes, mState->hasJobs())) return S_FALSE;
        mState->borrowedSession = false; return S_OK;
    }
    // The packet's authenticated neutral PIN transfers only on S_OK. A budget,
    // capacity, logical or pre-Execute creation failure leaves it with caller.
    HRESULT enqueueBorrowed(NativePublishedCopySource& source, std::uint64_t outputResource,
        std::uint64_t outputRevision, NativeTextureFinalizePlan plan,
        NativeTextureFinalizeTicket& output) noexcept
    {
        output = {};
        if (!mState || !mState->externalCopy) return E_UNEXPECTED;
        auto& state = *mState;
        if (FAILED(state.failure)) return state.failure;
        if (state.closing || !state.borrowedSession) return E_ABORT;
        const auto& snapshot = source.snapshot();
        if (!source.valid() || source.queue() != state.externalCopy || !plan.valid() ||
            !outputResource || !outputRevision || outputResource == completionInvalidValue ||
            outputRevision == completionInvalidValue || snapshot.validate() != SkyTextureCheck::Ready ||
            snapshot.format != SkyTextureFormat::LinearRGBA8 || snapshot.mips.size() != 1 ||
            source.physicalTicket().deviceEpoch != state.config.sourceCopy.deviceEpoch) return E_INVALIDARG;
        HRESULT hr = source.validateLogical(); if (hr != S_OK) return hr;
        std::size_t index = state.jobs.size();
        for (std::size_t i = 0; i < state.jobs.size(); ++i) if (state.jobs[i].phase == Phase::Empty) { index = i; break; }
        if (index == state.jobs.size()) return S_FALSE;
        if (state.nextSerial == completionInvalidValue) return HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW);
        NativeTextureMipLayout layout;
        if (!makeNativeTextureMipLayout(snapshot.mips[0].width, snapshot.mips[0].height, plan.mipMode, layout)) return E_INVALIDARG;
        if (plan.mipMode == NativeTextureMipMode::FullChainAreaBox)
        { hr = checkAreaSupport(state); if (FAILED(hr)) return hr; }
        D3D12_RESOURCE_DESC desc{}; desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = snapshot.mips[0].width; desc.Height = snapshot.mips[0].height;
        desc.DepthOrArraySize = 1; desc.MipLevels = static_cast<UINT16>(layout.count);
        desc.Format = DXGI_FORMAT_R32G32B32A32_FLOAT; desc.SampleDesc.Count = 1;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        const auto allocation = state.device->GetResourceAllocationInfo(0, 1, &desc);
        if (!allocation.SizeInBytes || allocation.SizeInBytes == completionInvalidValue ||
            allocation.SizeInBytes < layout.logicalBytes) return state.poison(E_FAIL);
        try
        {
            Job job; job.layout = layout; job.borrowed = true;
            job.output = std::make_shared<NativeFinalizedTexture::Data>();
            hr = job.output->owned.charge.acquire(state.budget, allocation.SizeInBytes); if (hr != S_OK) return hr;
            if (plan.mipMode == NativeTextureMipMode::FullChainAreaBox)
            { hr = ensureAreaPipeline(state); if (FAILED(hr)) return hr; }
            job.output->deviceIdentity = state.deviceIdentity;
            auto& info = job.output->info;
            info.owner = state.owner; info.deviceEpoch = state.config.sourceCopy.deviceEpoch; info.serial = state.nextSerial;
            info.resource = outputResource; info.revision = outputRevision;
            info.sourceResource = snapshot.resource; info.sourceRevision = snapshot.revision;
            info.conversion = plan.conversion; info.mipMode = plan.mipMode; info.role = snapshot.role;
            info.wrapU = snapshot.u; info.wrapV = snapshot.v; info.filter = snapshot.filter;
            info.width = snapshot.mips[0].width; info.height = snapshot.mips[0].height;
            info.mipLevels = layout.count; info.logicalBytes = layout.logicalBytes; info.allocationBytes = allocation.SizeInBytes;
            hr = createJobObjects(state, job, desc); if (FAILED(hr)) return hr;
            hr = source.validateLogical(); if (hr != S_OK) return hr;
            job.source = source.physicalTicket();
            auto origin = std::find_if(state.outputOrigins.begin(),state.outputOrigins.end(),
                [](const State::OutputOrigin& value) { return value.data.expired(); });
            if (origin == state.outputOrigins.end()) return E_UNEXPECTED;
            NativeDerivedMipMemoKey originKey;
            if (plan.mipMode == NativeTextureMipMode::FullChainAreaBox &&
                !makeNativeDerivedMipMemoKey(snapshot,{job.source.owner,job.source.deviceEpoch,job.source.serial,
                    job.source.resource,job.source.revision},state.config.sourceCopy.deviceEpoch,source.mGeneration,
                    static_cast<unsigned>(plan.conversion),plan.mipMode,originKey)) return E_INVALIDARG;
            origin->data = job.output; origin->key = originKey;
            job.ticket = {state.owner, info.deviceEpoch, state.nextSerial++, outputResource, outputRevision};
            job.publishedSource = std::move(source); // noexcept ownership commit.
            job.phase = Phase::CopyPending; output = job.ticket;
            state.jobs[index] = std::move(job); ++state.borrowedAdmissions; return S_OK;
        }
        catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch (...) { return E_FAIL; }
    }
    // Drain an already-issued session ticket after cancellation. Once poll has
    // reclaimed its slot, the unique owner/serial still proves it is historical.
    HRESULT cancelAndObserve(NativeTextureFinalizeTicket ticket) noexcept
    {
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        if (FAILED(state.failure)) return state.failure;
        if (!ticket.valid() || ticket.owner != state.owner || ticket.deviceEpoch != state.config.sourceCopy.deviceEpoch ||
            ticket.serial >= state.nextSerial) return E_INVALIDARG;
        auto* job = state.find(ticket);
        if (job) return state.cancelJob(*job);
        // A live serial with mismatched logical fields is malformed, not a
        // historical cancellation. Never lose the caller's cleanup handle.
        for (const auto& live : state.jobs)
            if (live.phase != Phase::Empty && live.ticket.serial == ticket.serial) return E_INVALIDARG;
        return S_OK;
    }

    HRESULT enqueue(const SkyTextureSnapshot& source, std::uint64_t outputResource,
        std::uint64_t outputRevision, NativeTextureFinalizePlan plan,
        NativeTextureFinalizeTicket& output) noexcept
    {
        output = {};
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        if (FAILED(state.failure)) return state.failure;
        if (state.closing) return E_ABORT;
        if (state.externalCopy) return E_UNEXPECTED; // No CPU upload in borrowed mode.
        if (!plan.valid() || !outputResource || !outputRevision || outputResource == completionInvalidValue ||
            outputRevision == completionInvalidValue || source.resource == completionInvalidValue ||
            source.revision == completionInvalidValue || source.validate() != SkyTextureCheck::Ready ||
            source.format != SkyTextureFormat::LinearRGBA8 || source.mips.size() != 1) return E_INVALIDARG;
        NativeTextureMipLayout layout;
        if (!makeNativeTextureMipLayout(source.mips[0].width, source.mips[0].height, plan.mipMode, layout))
            return E_INVALIDARG;
        std::size_t index = state.jobs.size();
        for (std::size_t i = 0; i < state.jobs.size(); ++i)
            if (state.jobs[i].phase == Phase::Empty) { index = i; break; }
        if (index == state.jobs.size()) return S_FALSE;
        if (state.nextSerial == completionInvalidValue || state.sourceRevisions[index] == completionInvalidValue - 1)
            return HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW);
        // Reject unsupported full chains without treating an invalid full-mip
        // allocation description as device poison. SingleLevel stays usable.
        if (plan.mipMode == NativeTextureMipMode::FullChainAreaBox)
        {
            const HRESULT hr = checkAreaSupport(state);
            if (FAILED(hr)) return hr;
        }
        D3D12_RESOURCE_DESC description{};
        description.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        description.Width = source.mips[0].width; description.Height = source.mips[0].height;
        description.DepthOrArraySize = 1;
        description.MipLevels = static_cast<UINT16>(layout.count);
        description.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
        description.SampleDesc.Count = 1;
        description.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        // Cheap necessary COPY-budget checks BEFORE a value-owned source can
        // be duplicated for ID renaming. The COPY owner remains authoritative.
        // validate() already bounds every input payload to 64 MiB.
        auto inputDescription = description;
        inputDescription.MipLevels = 1; // The COPY source is still exactly one RGBA8 level.
        inputDescription.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        inputDescription.Flags = D3D12_RESOURCE_FLAG_NONE;
        UINT64 uploadBytes = 0;
        state.device->GetCopyableFootprints(&inputDescription, 0, 1, 0, nullptr, nullptr, nullptr, &uploadBytes);
        const auto capacity = state.copy.telemetry();
        if (!uploadBytes || uploadBytes == completionInvalidValue) return state.poison(E_FAIL);
        if (uploadBytes > capacity.uploadSlotCapacityBytes) return E_INVALIDARG;
        const auto sourceAllocation = state.device->GetResourceAllocationInfo(0, 1, &inputDescription);
        if (!sourceAllocation.SizeInBytes || sourceAllocation.SizeInBytes == completionInvalidValue)
            return state.poison(E_FAIL);
        if (sourceAllocation.SizeInBytes > state.config.sourceCopy.destinationBytes) return E_OUTOFMEMORY;
        if (capacity.residentDestinationBytes > state.config.sourceCopy.destinationBytes ||
            sourceAllocation.SizeInBytes > state.config.sourceCopy.destinationBytes - capacity.residentDestinationBytes ||
            capacity.liveVersions >= state.config.sourceCopy.maxVersions ||
            capacity.queuedJobs + capacity.inFlightCopies >= state.config.sourceCopy.slotCount) return S_FALSE;
        const auto allocation = state.device->GetResourceAllocationInfo(0, 1, &description);
        if (!allocation.SizeInBytes || allocation.SizeInBytes == completionInvalidValue ||
            allocation.SizeInBytes < layout.logicalBytes) return state.poison(E_FAIL);
        try
        {
            Job job;
            job.layout = layout;
            job.output = std::make_shared<NativeFinalizedTexture::Data>();
            HRESULT hr = job.output->owned.charge.acquire(state.budget, allocation.SizeInBytes);
            if (hr != S_OK) return hr;
            if (plan.mipMode == NativeTextureMipMode::FullChainAreaBox)
            {
                hr = ensureAreaPipeline(state);
                if (FAILED(hr)) return hr;
            }
            job.output->deviceIdentity = state.deviceIdentity;
            auto& info = job.output->info;
            info.owner = state.owner; info.deviceEpoch = state.config.sourceCopy.deviceEpoch; info.serial = state.nextSerial;
            info.resource = outputResource; info.revision = outputRevision;
            info.sourceResource = source.resource; info.sourceRevision = source.revision;
            info.conversion = plan.conversion; info.mipMode = plan.mipMode; info.role = source.role;
            info.wrapU = source.u; info.wrapV = source.v; info.filter = source.filter;
            info.width = source.mips[0].width; info.height = source.mips[0].height;
            info.mipLevels = layout.count; info.logicalBytes = layout.logicalBytes;
            info.allocationBytes = allocation.SizeInBytes;
            hr = createJobObjects(state, job, description);
            if (FAILED(hr)) return hr;
            // Only this temporary CPU value is renamed; no caller bytes or
            // metadata are mutated, and no CPU pixel payload survives enqueue.
            SkyTextureSnapshot renamed = source;
            renamed.resource = static_cast<std::uint64_t>(index) + 1;
            renamed.revision = state.sourceRevisions[index] + 1;
            hr = state.copy.enqueueTexture(renamed, job.source);
            if (hr != S_OK)
            {
                const HRESULT child = state.copy.failureReason();
                return FAILED(child) ? state.poison(child) : hr;
            }
            state.sourceRevisions[index] = renamed.revision;
            job.ticket = {state.owner, info.deviceEpoch, state.nextSerial++, outputResource, outputRevision};
            job.phase = Phase::CopyPending;
            output = job.ticket;
            state.jobs[index] = std::move(job);
            return S_OK;
        }
        catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch (...) { return E_FAIL; }
    }

    // Observation/reclamation only. No COPY admission or post Execute here.
    HRESULT poll() noexcept
    {
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        if (FAILED(state.failure)) return state.failure;
        HRESULT hr = state.sourceCopy().poll();
        if (FAILED(hr)) return state.poison(hr);
        const auto completed = state.postFence->GetCompletedValue();
        if (completed == completionInvalidValue)
        {
            const HRESULT removed = state.device->GetDeviceRemovedReason();
            return state.poison(FAILED(removed) ? removed : DXGI_ERROR_DEVICE_REMOVED);
        }
        if (completed < state.observedPost || completed > state.issuedPost) return state.poison(E_FAIL);
        state.observedPost = completed;
        for (auto& job : state.jobs)
        {
            if (job.phase == Phase::PostPending && job.postCompletion.value <= completed)
            {
                if (job.postCompletion.timeline != state.postTimeline || !job.copyCompletion.valid())
                    return state.poison(E_UNEXPECTED);
                ++state.postCompletions;
                hr = state.retireSource(job);
                if (FAILED(hr)) return hr;
                if (job.cancelRequested)
                {
                    // The real post point completed; all its GPU objects may
                    // now be dropped even if the COPY owner's sample lagged.
                    job.list.Reset(); job.allocator.Reset(); job.descriptors.Reset(); job.output.reset();
                    job.phase = Phase::Cancelled;
                    if (!job.source.valid()) job = {};
                }
                else
                {
                    job.output->info.completion = job.postCompletion;
                    job.output->completed = true;
                    job.phase = Phase::Ready;
                }
            }
            else if (job.phase == Phase::Cancelled)
            {
                hr = state.cancelUnsubmitted(job);
                if (FAILED(hr)) return hr;
                if (hr == S_OK) job = {};
            }
        }
        return S_OK;
    }

    // Zero disables admission in that phase; (0,0) is exactly poll-only.
    // S_OK means a healthy pump, never that every requested version is ready.
    HRESULT pump(unsigned maxCopyJobs = 1, unsigned maxPostJobs = 1) noexcept
    {
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        if (state.closing) return E_ABORT;
        HRESULT hr = poll();
        if (FAILED(hr)) return hr;
        if (maxCopyJobs && !state.externalCopy)
        {
            hr = state.copy.submitPending((std::min)(maxCopyJobs, static_cast<unsigned>(state.config.maxJobs)));
            if (FAILED(hr)) return state.poison(hr);
            hr = poll();
            if (FAILED(hr)) return hr;
        }
        unsigned submitted = 0;
        for (auto& job : state.jobs)
        {
            if (job.phase != Phase::CopyPending || submitted == maxPostJobs) continue;
            NativeCopyTextureView input;
            if (job.borrowed) { input = job.publishedSource.physicalView(); hr = S_OK; }
            else hr = state.copy.ready(job.source, input);
            if (hr == S_FALSE) continue;
            if (FAILED(hr)) return state.poison(hr);
            hr = submitPost(state, job, input);
            if (hr == S_FALSE) continue;
            if (FAILED(hr)) return hr;
            ++submitted;
        }
        return S_OK;
    }

    HRESULT takeCompleted(NativeTextureFinalizeTicket ticket, NativeFinalizedTexture& output) noexcept
    {
        if (!mState) return E_UNEXPECTED;
        auto& state = *mState;
        if (FAILED(state.failure)) return state.failure;
        if (state.closing) return E_ABORT;
        if (output.valid()) return E_INVALIDARG; // Failure never replaces a prior token.
        auto* job = state.find(ticket);
        if (!job) return E_INVALIDARG;
        if (job->cancelRequested) return E_ABORT;
        if (job->phase == Phase::Failed) return job->failure;
        if (job->phase != Phase::Ready) return E_PENDING;
        NativeFinalizedTexture candidate(job->output);
        if (!candidate.valid()) return state.poison(E_UNEXPECTED);
        // Any still-retiring source is owned by copy, not this recycled jobslot.
        output = std::move(candidate);
        *job = {};
        return S_OK;
    }
    HRESULT cancel(NativeTextureFinalizeTicket ticket) noexcept
    {
        if (!mState) return E_UNEXPECTED;
        if (FAILED(mState->failure)) return mState->failure;
        auto* job = mState->find(ticket);
        return job ? mState->cancelJob(*job) : E_INVALIDARG;
    }
    void poisonUncertainSubmission(HRESULT reason = E_FAIL) noexcept
    { if (mState) (void)mState->poison(reason); }
    HRESULT failureReason() const noexcept { return mState ? mState->failure : S_OK; }

    HRESULT closeNonBlocking() noexcept
    {
        if (!mState) return S_OK;
        auto& state = *mState;
        if (FAILED(state.failure)) return state.failure;
        // Do not latch closing while a child stream still needs cancellation
        // and observation. The cache closes us only after that session releases.
        if (state.externalCopy && state.borrowedSession) return S_FALSE;
        state.closing = true;
        for (auto& job : state.jobs)
            if (job.phase != Phase::Empty)
            {
                const HRESULT hr = state.cancelJob(job);
                if (FAILED(hr)) return hr;
            }
        HRESULT hr = poll();
        if (FAILED(hr)) return hr;
        if (state.hasJobs() || state.budget->snapshot().liveOutputs) return S_FALSE;
        if (!state.externalCopy)
        {
            hr = state.copy.closeNonBlocking();
            if (hr != S_OK) return hr;
        }
        mState.reset();
        return S_OK;
    }

    NativeTextureFinalizerTelemetry telemetry() const noexcept
    {
        NativeTextureFinalizerTelemetry output{};
        if (!mState) return output;
        const auto& state = *mState;
        output.copy = state.copy.telemetry();
        output.borrowedSource = state.externalCopy != nullptr; output.borrowedSession = state.borrowedSession;
        if (state.externalCopy) output.sourceCopy = state.externalCopy->telemetry();
        output.borrowedAdmissions = state.borrowedAdmissions;
        output.postSubmissions = state.postSubmissions; output.postCompletions = state.postCompletions;
        output.baseDispatches = state.baseDispatches; output.mipDispatches = state.mipDispatches;
        output.cancelledBeforePost = state.cancelledBeforePost; output.cancelledAfterPost = state.cancelledAfterPost;
        const auto budget = state.budget->snapshot();
        output.outputBytes = budget.residentBytes; output.outputPeakBytes = budget.peakBytes;
        output.liveOutputs = budget.liveOutputs;
        output.memoRetainedOutputs = state.memoRetainedCount;
        output.memoRetainedBytes = state.memoRetainedBytes;
        for (const auto& job : state.jobs) if (job.phase != Phase::Empty) ++output.liveJobs;
        output.closing = state.closing; output.poisoned = FAILED(state.failure);
        return output;
    }
    // Borrowed queues: test Wait gates only. No external signal of either
    // component completion fence, and no work touching component resources.
    ID3D12CommandQueue* copyQueue() const noexcept { return mState ? mState->copy.copyQueue() : nullptr; }
    ID3D12CommandQueue* postQueue() const noexcept { return mState ? mState->postQueue.Get() : nullptr; }
};
}
