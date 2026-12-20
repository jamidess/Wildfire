// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Controlled per-Once finalization of the EXACT already captured CPU textures.
// The public ViewerTextureInbox remains owned solely by the existing COPY cache.
// FrozenCpu uploads again; PublishedCopy borrows the existing exact source.
// Optional memo reuse stages opaque completed outputs, never old DIRECT leases.
// One owner, one actual DIRECT
// reservation and one immutable draw packet prevent signal-order ambiguity.
// Lifetime precondition: destroy every adopting renderer/binding wrapper BEFORE
// this owner's close can return S_OK and destroy its private stream. OnceJob
// enforces renderer completion/release, then texture-owner close, then request.
#pragma once
#include "firedodo_native_finalized_texture_bindings.h"
#include "firedodo_native_copy_texture_cache.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <utility>
#include <vector>

namespace firedodo_native
{
enum class NativeFinalizedOnceTextureSource : unsigned { FrozenCpu = 0, PublishedCopy = 1 };
inline bool validNativeFinalizedOnceTextureSource(NativeFinalizedOnceTextureSource mode) noexcept
{ return mode == NativeFinalizedOnceTextureSource::FrozenCpu || mode == NativeFinalizedOnceTextureSource::PublishedCopy; }

struct NativeFinalizedOnceTextureConfig
{
    std::uint64_t maxSourceBytes = 32ull * 1024 * 1024;
    std::uint64_t maxOutputBytes = 64ull * 1024 * 1024;
    std::uint64_t copyUploadBytes = 64ull * 1024 * 1024;
    std::uint64_t copyDestinationBytes = 64ull * 1024 * 1024;
    std::size_t maxSources = 16;
    unsigned copyJobsPerFrame = 2, postJobsPerFrame = 2;
    NativeFinalizedSamplingPolicy samplingPolicy = NativeFinalizedSamplingPolicy::PreserveCaptured;
    NativeFinalizedOnceTextureSource sourceMode = NativeFinalizedOnceTextureSource::FrozenCpu;
    bool reuseCompletedOutputs = false;
};

struct NativeFinalizedOnceTextureTelemetry
{
    NativeFinalizedTextureStreamTelemetry stream{};
    std::uint64_t reservation = 0, sourceBytes = 0, outputAllocationBytes = 0;
    std::uint64_t submittedTails = 0, unusedTails = 0, admissionPumps = 0, lastFrame = 0;
    std::size_t sourceCount = 0, uniqueSources = 0;
    bool tailIssued = false, tailObserved = false, executionPossible = false;
    bool ready = false, closing = false, poisoned = false;
    NativeFinalizedSamplingPolicy samplingPolicy = NativeFinalizedSamplingPolicy::PreserveCaptured;
    NativeFinalizedOnceTextureSource sourceMode = NativeFinalizedOnceTextureSource::FrozenCpu;
    bool reuseCompletedOutputs = false, memoHit = false, memoStored = false;
};

class NativeFinalizedOnceTextures
{
    template<class T> using Com = Microsoft::WRL::ComPtr<T>;
    struct State
    {
        // Metadata/generation context only; frozen mode never consumes events
        // from this inbox. Do not expose it to producers or the public cache.
        ViewerTextureInbox inbox{ViewerTextureInboxLimits{
            32ull * 1024 * 1024, 32ull * 1024 * 1024, 32, 32, 8192, 0, 0}};
        NativeFinalizedTextureStream stream;
        NativeFinalizedTextureBindings early;
        Com<ID3D12Device> device;
        Com<ID3D12CommandQueue> queue;
        Com<ID3D12Fence> fence;
        Com<IUnknown> queueIdentity, fenceIdentity;
        fence_timeline_detail::FenceBinding fenceBinding;
        NativeFinalizedOnceTextureConfig config;
        NativeCopyTextureCache* sourceCache = nullptr;
        std::vector<SkyTextureSnapshot> sources;
        std::vector<SkyTextureSnapshot> uniqueSources;
        std::vector<std::size_t> uniqueIndices;
        std::uint64_t epoch = 0, sourceBytes = 0, outputBytes = 0, lastFrame = 0;
        std::uint64_t submittedTails = 0, unusedTails = 0, admissionPumps = 0;
        HRESULT failure = S_OK;
        bool frameSeen = false, prepared = false, tailIssued = false, tailObserved = false;
        bool executionPossible = false, closing = false;
        bool memoHit = false, memoAttempted = false, memoStored = false;

        HRESULT poison(HRESULT reason) noexcept
        {
            if (SUCCEEDED(reason)) reason = E_FAIL;
            if (SUCCEEDED(failure)) failure = reason;
            stream.poisonUncertainSubmission(failure);
            return failure;
        }
        HRESULT health() noexcept
        {
            if (FAILED(failure)) return failure;
            if (FAILED(stream.failureReason())) return poison(stream.failureReason());
            if (sourceCache)
            {
                const auto sourceFailure = sourceCache->failureReason();
                if (FAILED(sourceFailure)) return poison(sourceFailure);
            }
            const HRESULT hr = device->GetDeviceRemovedReason();
            return FAILED(hr) ? poison(hr) : S_OK;
        }
        HRESULT observeTail() noexcept
        {
            HRESULT hr = health();
            if (FAILED(hr)) return hr;
            const auto completed = fence->GetCompletedValue();
            if (completed == completionInvalidValue)
            {
                const HRESULT removed = device->GetDeviceRemovedReason();
                return poison(FAILED(removed) ? removed : DXGI_ERROR_DEVICE_REMOVED);
            }
            if (completed > 1 || (!tailIssued && completed != 0) || (tailObserved && completed != 1))
                return poison(E_FAIL);
            if (tailIssued && completed == 1 && !tailObserved)
            {
                // ONLY our exclusive real DIRECT fence supplies this value.
                // Neither renderer-private values nor producer fences enter it.
                hr = stream.retire(completed);
                if (FAILED(hr)) return poison(hr);
                tailObserved = true;
            }
            return S_OK;
        }
        HRESULT issueTail(bool submitted) noexcept
        {
            const HRESULT healthy = health();
            if (FAILED(healthy)) return healthy;
            if (tailIssued) return E_UNEXPECTED;
            const HRESULT hr = queue->Signal(fence.Get(), 1);
            if (FAILED(hr)) return poison(hr);
            tailIssued = true; executionPossible = false;
            if (submitted) ++submittedTails; else ++unusedTails;
            return S_OK;
        }
    };
    std::unique_ptr<State> m;

    HRESULT creationFailed(HRESULT reason) noexcept
    {
        if (!m) return reason;
        // create has NEVER Executed or imported a cache consumer. An ordinary
        // allocation/initialization failure can close its healthy CPU offers
        // without signalling an unused draw reservation. A known terminal
        // failure must not be followed by cleanup queries or partial release.
        if (FAILED(m->stream.failureReason())) return m->poison(m->stream.failureReason());
        if (m->sourceCache)
        {
            const auto sourceFailure = m->sourceCache->failureReason();
            if (FAILED(sourceFailure)) return m->poison(sourceFailure);
        }
        if (reason == DXGI_ERROR_DEVICE_REMOVED || reason == DXGI_ERROR_DEVICE_RESET ||
            reason == DXGI_ERROR_DEVICE_HUNG || reason == DXGI_ERROR_DRIVER_INTERNAL_ERROR)
            return m->poison(reason);
        const HRESULT healthy = m->device->GetDeviceRemovedReason();
        if (FAILED(healthy)) return m->poison(healthy);
        const HRESULT closed = m->stream.closeNonBlocking();
        if (closed == S_OK) { m.reset(); return reason; }
        return m->poison(FAILED(closed) ? closed : reason);
    }

    static bool formatSupported(ID3D12Device* device, DXGI_FORMAT format,
        UINT required1, UINT required2) noexcept
    {
        D3D12_FEATURE_DATA_FORMAT_SUPPORT support{}; support.Format = format;
        return SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &support, sizeof(support))) &&
            (static_cast<UINT>(support.Support1) & required1) == required1 &&
            (static_cast<UINT>(support.Support2) & required2) == required2;
    }
public:
    NativeFinalizedOnceTextures() = default;
    NativeFinalizedOnceTextures(const NativeFinalizedOnceTextures&) = delete;
    NativeFinalizedOnceTextures& operator=(const NativeFinalizedOnceTextures&) = delete;
    ~NativeFinalizedOnceTextures()
    {
        // Explicit close S_OK is mandatory. No late device queries, signals,
        // waits or partial destruction of stream/cache/fence owners here.
        if (m) (void)m.release();
    }

    HRESULT create(ID3D12Device* device, ID3D12CommandQueue* queue, std::uint64_t epoch,
        const std::vector<SkyTextureSnapshot>& sources,
        const NativeFinalizedOnceTextureConfig& config = {}, NativeCopyTextureCache* sourceCache = nullptr) noexcept
    {
        if (m) return E_UNEXPECTED;
        constexpr std::uint64_t sourceLimit = 32ull * 1024 * 1024;
        constexpr std::uint64_t outputLimit = 64ull * 1024 * 1024;
        if (!device || !queue || queue->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_DIRECT ||
            !epoch || epoch == completionInvalidValue || sources.empty() || !config.maxSources ||
            config.maxSources > NativeFinalizedTextureBindings::maxSources || sources.size() > config.maxSources ||
            !config.maxSourceBytes || config.maxSourceBytes > sourceLimit ||
            config.maxOutputBytes < 4096 || config.maxOutputBytes > outputLimit ||
            config.copyUploadBytes < 1024 || config.copyUploadBytes > outputLimit ||
            config.copyDestinationBytes < 4096 || config.copyDestinationBytes > outputLimit ||
            !config.copyJobsPerFrame || config.copyJobsPerFrame > 2 ||
            !config.postJobsPerFrame || config.postJobsPerFrame > 2 ||
            !validNativeFinalizedSamplingPolicy(config.samplingPolicy) ||
            !validNativeFinalizedOnceTextureSource(config.sourceMode) ||
            (config.sourceMode == NativeFinalizedOnceTextureSource::PublishedCopy && !sourceCache) ||
            (config.reuseCompletedOutputs && config.sourceMode != NativeFinalizedOnceTextureSource::PublishedCopy)) return E_INVALIDARG;
        // Fixed native policy is preflighted before State allocation, device
        // queries or producer offers. No fallback or source reinterpretation.
        for (const auto& source : sources)
            if (!nativeFinalizedSamplingSupportsFilter(config.samplingPolicy, source.filter)) return E_INVALIDARG;
        try
        {
            const HRESULT removed = device->GetDeviceRemovedReason();
            if (FAILED(removed)) return removed;
            Com<ID3D12Device> queueDevice; Com<IUnknown> expected, actual, queueIdentity;
            HRESULT hr = device->QueryInterface(IID_PPV_ARGS(&expected));
            if (SUCCEEDED(hr)) hr = queue->GetDevice(IID_PPV_ARGS(&queueDevice));
            if (SUCCEEDED(hr)) hr = queueDevice.As(&actual);
            if (SUCCEEDED(hr)) hr = queue->QueryInterface(IID_PPV_ARGS(&queueIdentity));
            if (FAILED(hr)) return hr;
            if (expected.Get() != actual.Get()) return E_INVALIDARG;
            const UINT inputUse = D3D12_FORMAT_SUPPORT1_TEXTURE2D | D3D12_FORMAT_SUPPORT1_SHADER_LOAD;
            const UINT outputUse = D3D12_FORMAT_SUPPORT1_TEXTURE2D | D3D12_FORMAT_SUPPORT1_SHADER_LOAD |
                D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE | D3D12_FORMAT_SUPPORT1_MIP |
                D3D12_FORMAT_SUPPORT1_TYPED_UNORDERED_ACCESS_VIEW;
            if (!formatSupported(device, DXGI_FORMAT_R8G8B8A8_UNORM, inputUse, 0) ||
                !formatSupported(device, DXGI_FORMAT_R32G32B32A32_FLOAT, outputUse,
                    D3D12_FORMAT_SUPPORT2_UAV_TYPED_STORE)) return DXGI_ERROR_UNSUPPORTED;
            std::uint64_t sourceBytes = 0, outputBytes = 0;
            std::vector<std::size_t> unique;
            std::vector<std::uint64_t> hashes(sources.size());
            unique.reserve(sources.size());
            // Whole-packet preflight BEFORE creating owners or admitting work.
            // All outputs must coexist before the one draw packet can be built.
            for (std::size_t index = 0; index < sources.size(); ++index)
            {
                const auto& source = sources[index];
                if (source.validate() != SkyTextureCheck::Ready || source.format != SkyTextureFormat::LinearRGBA8 ||
                    source.mips.size() != 1 || source.resource == completionInvalidValue ||
                    source.revision == completionInvalidValue) return E_INVALIDARG;
                const auto bytes = skyTextureMipBytes(source);
                if (bytes > config.maxSourceBytes - sourceBytes) return E_OUTOFMEMORY;
                sourceBytes += bytes; hashes[index] = skyTextureContentRevision(source);
                bool duplicate = false;
                for (auto prior : unique)
                    if (sources[prior].resource == source.resource)
                    {
                        const auto& first = sources[prior];
                        if (first.revision != source.revision || hashes[prior] != hashes[index] ||
                            first.role != source.role || first.format != source.format ||
                            first.u != source.u || first.v != source.v || first.filter != source.filter ||
                            first.lastMip != source.lastMip || first.mips[0].width != source.mips[0].width ||
                            first.mips[0].height != source.mips[0].height ||
                            first.mips[0].bytes.size() != source.mips[0].bytes.size() ||
                            std::memcmp(first.mips[0].bytes.data(), source.mips[0].bytes.data(), source.mips[0].bytes.size()))
                            return E_INVALIDARG;
                        duplicate = true; break;
                    }
                if (duplicate) continue;
                NativeTextureMipLayout layout;
                if (!makeNativeTextureMipLayout(source.mips[0].width, source.mips[0].height,
                    NativeTextureMipMode::FullChainAreaBox, layout)) return E_INVALIDARG;
                D3D12_RESOURCE_DESC desc{};
                desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
                desc.Width = source.mips[0].width; desc.Height = source.mips[0].height;
                desc.DepthOrArraySize = 1; desc.MipLevels = static_cast<UINT16>(layout.count);
                desc.Format = DXGI_FORMAT_R32G32B32A32_FLOAT; desc.SampleDesc.Count = 1;
                desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
                const auto output = device->GetResourceAllocationInfo(0, 1, &desc);
                if (!output.SizeInBytes || output.SizeInBytes == completionInvalidValue ||
                    output.SizeInBytes < layout.logicalBytes) return E_FAIL;
                if (output.SizeInBytes > config.maxOutputBytes - outputBytes) return E_OUTOFMEMORY;
                outputBytes += output.SizeInBytes;
                desc.MipLevels = 1; desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; desc.Flags = D3D12_RESOURCE_FLAG_NONE;
                UINT64 uploadBytes = 0;
                device->GetCopyableFootprints(&desc, 0, 1, 0, nullptr, nullptr, nullptr, &uploadBytes);
                // Two COPY partitions: reject a job that could never fit one.
                if (!uploadBytes || uploadBytes == completionInvalidValue) return E_FAIL;
                const auto slotCapacity = (config.copyUploadBytes / 2) & ~std::uint64_t(511);
                if (uploadBytes > slotCapacity) return E_OUTOFMEMORY;
                const auto input = device->GetResourceAllocationInfo(0, 1, &desc);
                if (!input.SizeInBytes || input.SizeInBytes == completionInvalidValue) return E_FAIL;
                if (input.SizeInBytes > config.copyDestinationBytes) return E_OUTOFMEMORY;
                unique.push_back(index);
            }
            auto state = std::make_unique<State>();
            state->config = config; state->device = device; state->queue = queue;
            if (config.sourceMode == NativeFinalizedOnceTextureSource::PublishedCopy) state->sourceCache = sourceCache;
            state->queueIdentity = std::move(queueIdentity); state->epoch = epoch;
            state->sourceBytes = sourceBytes; state->outputBytes = outputBytes;
            state->sources = sources; state->uniqueIndices = std::move(unique);
            for (auto& source : state->sources) shareSkyTextureMips(source);
            state->uniqueSources.reserve(state->uniqueIndices.size());
            for (auto index : state->uniqueIndices) state->uniqueSources.push_back(state->sources[index]);
            state->inbox.configure(true, epoch);
            m = std::move(state);
            NativeFinalizedTextureStreamConfig stream;
            stream.maxEntries = m->uniqueIndices.size(); stream.cpuBytes = config.maxSourceBytes;
            stream.frozenSourceOnly = true;
            stream.finalizer.maxJobs = 2;
            stream.finalizer.maxLiveOutputs = (std::max)(std::size_t(4), m->uniqueIndices.size() + 1);
            stream.finalizer.maxOutputBytes = config.maxOutputBytes;
            stream.finalizer.sourceCopy.deviceEpoch = epoch;
            stream.finalizer.sourceCopy.slotCount = 2;
            stream.finalizer.sourceCopy.uploadBytes = config.copyUploadBytes;
            stream.finalizer.sourceCopy.destinationBytes = config.copyDestinationBytes;
            stream.finalizer.sourceCopy.maxVersions = 32;
            stream.cacheBudget.maxEntries = m->uniqueIndices.size();
            stream.cacheBudget.maxResidentBytes = config.maxOutputBytes;
            stream.cacheBudget.maxStagingBytes = 4096;
            if (m->sourceCache)
            {
                if (!m->sourceCache->matchesConsumerQueue(queue)) return creationFailed(E_INVALIDARG);
                hr = m->sourceCache->ensurePublishedFinalizer(stream.externalFinalizer);
                if (hr != S_OK) return creationFailed(hr);
            }
            hr = m->stream.create(device, epoch, m->inbox, stream);
            if (hr != S_OK) return creationFailed(hr);
            hr = device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m->fence));
            if (SUCCEEDED(hr)) hr = m->fence.As(&m->fenceIdentity);
            if (SUCCEEDED(hr)) hr = fence_timeline_detail::bindFence(m->fenceIdentity.Get(), m->fenceBinding);
            if (FAILED(hr)) return creationFailed(hr);
            std::vector<NativeFinalizedTexture> memoHits;
            if (m->sourceCache)
            {
                NativeTextureFinalizePlan plan; plan.mipMode = NativeTextureMipMode::FullChainAreaBox;
                hr = m->sourceCache->prepareDerivedPacket(m->uniqueSources, plan,
                    config.reuseCompletedOutputs, m->outputBytes, memoHits);
                if (FAILED(hr)) return creationFailed(hr);
                if (hr != S_OK && hr != S_FALSE) return creationFailed(E_UNEXPECTED);
                m->memoHit = hr == S_OK;
                if (m->memoHit && memoHits.size() != m->uniqueIndices.size()) return creationFailed(E_UNEXPECTED);
            }
            std::size_t memoIndex = 0;
            for (auto index : m->uniqueIndices)
            {
                if (m->memoHit)
                    hr = m->stream.offerCompletedFrozenSource(m->sources[index], memoHits[memoIndex++]);
                else if (m->sourceCache)
                {
                    NativePublishedCopySource source;
                    hr = m->sourceCache->pinPublishedSource(m->sources[index], source);
                    if (hr == S_OK) hr = m->stream.offerPublishedSource(source);
                    if (hr != S_OK)
                    {
                        const auto cancelled = source.cancel();
                        if (FAILED(cancelled)) return m->poison(cancelled);
                    }
                }
                else hr = m->stream.offerFrozenSource(m->sources[index]);
                if (hr != S_OK) return creationFailed(FAILED(hr) ? hr : E_UNEXPECTED);
            }
            return S_OK; // CPU offers only; no COPY/COMPUTE/DIRECT Execute.
        }
        catch (const std::bad_alloc&) { return creationFailed(E_OUTOFMEMORY); }
        catch (...) { return creationFailed(E_FAIL); }
    }

    HRESULT poll(std::uint64_t frame) noexcept
    {
        if (!m) return E_UNEXPECTED;
        if (FAILED(m->failure)) return m->failure;
        if (m->closing) return E_ABORT;
        if (frame == completionInvalidValue || (m->frameSeen && frame < m->lastFrame)) return E_INVALIDARG;
        HRESULT hr = m->observeTail();
        if (FAILED(hr)) return hr;
        const bool fresh = !m->frameSeen || frame != m->lastFrame;
        m->frameSeen = true; m->lastFrame = frame;
        // A moved packet is still historically prepared. Do not reconstruct it
        // after adoption, and never submit more producer work in the same frame.
        const bool admit = fresh && !m->prepared && !m->tailIssued;
        hr = m->stream.pump(0, admit ? m->config.copyJobsPerFrame : 0,
            admit ? m->config.postJobsPerFrame : 0, admit ? m->config.copyUploadBytes : 0);
        if (FAILED(hr))
        {
            // Healthy pre-Execute rejection is local to this session.
            if (m->sourceCache && SUCCEEDED(m->stream.failureReason())) return hr;
            return m->poison(hr);
        }
        if (admit) ++m->admissionPumps;
        if (m->prepared) return S_OK;
        const auto stats = m->stream.telemetry();
        if (stats.completedUnpublished + stats.published < m->uniqueIndices.size()) return E_PENDING;
        hr = m->early.create(m->stream, m->queue.Get(), m->epoch, 1, m->sources, m->config.samplingPolicy);
        if (hr == E_PENDING || hr == S_FALSE || hr == E_OUTOFMEMORY) return E_PENDING;
        if (hr != S_OK) return m->poison(hr);
        // Memo retention is best effort and transactional. All real DIRECT
        // consumers still belong to this private stream/fence and close gate.
        if (m->config.reuseCompletedOutputs && !m->memoAttempted)
        {
            m->memoAttempted = true;
            try
            {
                std::vector<NativeFinalizedTexture> completed;
                completed.reserve(m->uniqueSources.size());
                bool available = true;
                for (const auto& source : m->uniqueSources)
                {
                    NativeFinalizedTexture token;
                    if (m->stream.retainCompleted(source.resource, source.revision, token) != S_OK)
                    { available = false; break; }
                    completed.push_back(std::move(token));
                }
                if (available)
                {
                    NativeTextureFinalizePlan plan; plan.mipMode = NativeTextureMipMode::FullChainAreaBox;
                    const HRESULT stored = m->sourceCache->rememberDerivedPacket(m->uniqueSources, plan, completed);
                    m->memoStored = stored == S_OK;
                    if (FAILED(m->sourceCache->failureReason())) return m->poison(m->sourceCache->failureReason());
                }
            }
            catch (const std::bad_alloc&) {} // A cache miss remains a valid draw.
            catch (...) {} // No partial memo publication/retention on failure.
        }
        m->prepared = true; return S_OK;
    }

    NativeFinalizedTextureBindings* earlyBindingsForAdoption() noexcept
    { return m && !m->closing && !m->tailIssued && m->early.created() ? &m->early : nullptr; }
    void executionPossible() noexcept
    { if (m && !m->closing && !m->tailIssued && SUCCEEDED(m->failure)) m->executionPossible = true; }
    HRESULT submitted() noexcept
    {
        if (!m) return E_UNEXPECTED;
        if (FAILED(m->failure)) return m->failure;
        if (m->closing || !m->prepared || !m->executionPossible || m->tailIssued) return E_UNEXPECTED;
        // Called immediately AFTER the real raster submit on this exact queue.
        return m->issueTail(true);
    }
    HRESULT cancel() noexcept
    {
        if (!m) return S_OK;
        if (FAILED(m->failure)) return m->failure;
        if (m->tailIssued) return S_OK;
        if (m->executionPossible) return m->poison(E_FAIL);
        m->closing = true;
        // No draw could Execute. Fulfill the unused reservation with an actual
        // same-queue tail, never a CPU fence Signal or invented completed value.
        return m->issueTail(false);
    }
    HRESULT closeNonBlocking() noexcept
    {
        if (!m) return S_OK;
        if (FAILED(m->failure)) return m->failure;
        m->closing = true;
        if (!m->tailIssued)
        {
            const HRESULT cancelled = cancel();
            if (FAILED(cancelled)) return cancelled;
        }
        HRESULT hr = m->observeTail();
        if (FAILED(hr)) return hr;
        if (!m->tailObserved) return S_FALSE;
        m->early = NativeFinalizedTextureBindings{};
        hr = m->stream.closeNonBlocking();
        if (FAILED(hr)) return m->poison(hr);
        if (hr == S_OK) m.reset();
        return hr;
    }
    bool created() const noexcept { return m != nullptr; }
    HRESULT retainCompletedOutput(std::uint64_t resource, std::uint64_t revision,
        NativeFinalizedTexture& output) noexcept
    {
        if (!m || m->closing || !m->prepared) return E_PENDING;
        return m->stream.retainCompleted(resource, revision, output);
    }
    HRESULT failureReason() const noexcept { return m ? m->failure : S_OK; }
    void poisonUncertainSubmission(HRESULT reason = E_FAIL) noexcept { if (m) (void)m->poison(reason); }
    bool matchesConsumerQueue(ID3D12CommandQueue* queue) const noexcept
    {
        if (!m || !queue) return false;
        Com<IUnknown> identity;
        return SUCCEEDED(queue->QueryInterface(IID_PPV_ARGS(&identity))) && identity.Get() == m->queueIdentity.Get();
    }
    NativeFinalizedOnceTextureTelemetry telemetry() const noexcept
    {
        NativeFinalizedOnceTextureTelemetry result;
        if (!m) return result;
        result.stream = m->stream.telemetry(); result.reservation = 1;
        result.sourceBytes = m->sourceBytes; result.outputAllocationBytes = m->outputBytes;
        result.submittedTails = m->submittedTails; result.unusedTails = m->unusedTails;
        result.admissionPumps = m->admissionPumps; result.lastFrame = m->lastFrame;
        result.sourceCount = m->sources.size(); result.uniqueSources = m->uniqueIndices.size();
        result.tailIssued = m->tailIssued; result.tailObserved = m->tailObserved;
        result.executionPossible = m->executionPossible; result.ready = m->prepared;
        result.closing = m->closing; result.poisoned = FAILED(m->failure);
        result.samplingPolicy = m->config.samplingPolicy; result.sourceMode = m->config.sourceMode;
        result.reuseCompletedOutputs = m->config.reuseCompletedOutputs;
        result.memoHit = m->memoHit; result.memoStored = m->memoStored; return result;
    }
    // Borrowed test gates/observations only. External code MUST NOT signal the
    // owned DIRECT fence. Tests gate our known queue with a SEPARATE fence.
    ID3D12CommandQueue* copyQueue() const noexcept { return m ? m->stream.copyQueue() : nullptr; }
    ID3D12CommandQueue* postQueue() const noexcept { return m ? m->stream.postQueue() : nullptr; }
    ID3D12Fence* directFenceForTesting() const noexcept { return m ? m->fence.Get() : nullptr; }
};
}
