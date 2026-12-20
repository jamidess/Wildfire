// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Prepared, single-use descriptor borrows from a finalized texture stream.
// The stream outlives this packet AND its adopting renderer. The caller owns
// ONE ordered actual DIRECT fence domain, reserves before create, and signals
// that reservation AFTER actual renderer submission on consumerQueue. Even a
// partial/failed create or abandoned recording must have its reservation safely
// fulfilled/observed by the caller. This class never signals or proves a fence.
#pragma once
#include "firedodo_native_finalized_texture_stream.h"
#include "firedodo_native_finalized_sampling_policy.h"
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

namespace firedodo_native
{
class NativeFinalizedTextureBindings
{
    struct Binding
    {
        std::uint64_t resource = 0, revision = 0, sourceHash = 0;
        NativeCachedTextureLease lease{};
        D3D12_SAMPLER_DESC drawSampler{};
    };
    NativeFinalizedTextureStream* mStream = nullptr;
    Microsoft::WRL::ComPtr<IUnknown> mQueueIdentity, mDeviceIdentity;
    std::vector<Binding> mBindings;
    std::uint64_t mEpoch = 0, mGeneration = 0, mReservation = 0;
    NativeFinalizedSamplingPolicy mSamplingPolicy = NativeFinalizedSamplingPolicy::PreserveCaptured;
    bool mExecutionPossible = false, mSubmissionSucceeded = false;

    static D3D12_SAMPLER_DESC sourceSampler(const SkyTextureSnapshot& source,
        std::size_t generatedMipCount) noexcept
    {
        D3D12_SAMPLER_DESC sampler{};
        sampler.Filter = skyTextureNativeFilter(source.filter);
        const auto address = [](SkyTextureWrap wrap) {
            return wrap == SkyTextureWrap::Repeat ? D3D12_TEXTURE_ADDRESS_MODE_WRAP :
                wrap == SkyTextureWrap::Mirror ? D3D12_TEXTURE_ADDRESS_MODE_MIRROR : D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        };
        sampler.AddressU = address(source.u); sampler.AddressV = address(source.v);
        sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.MaxAnisotropy = 1; sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
        sampler.MaxLOD = skyTextureNativeMaxLOD(source.filter, generatedMipCount);
        return sampler;
    }
    void abandon() noexcept
    {
        // CPU-only poison. A failed Execute/Signal path must retain the stream's
        // entire State. Normal successful submission still needs the caller's
        // actual external DIRECT signal/observation; this acknowledgement does
        // not authorize retirement or another use of these physical borrows.
        if (mStream && mExecutionPossible && !mSubmissionSucceeded)
            mStream->poisonUncertainSubmission(E_FAIL);
    }
    void transition(ID3D12GraphicsCommandList* list, D3D12_RESOURCE_STATES before,
        D3D12_RESOURCE_STATES after) const noexcept
    {
        for (std::size_t index = 0; index < mBindings.size(); ++index)
        {
            auto* resource = mBindings[index].lease.texture;
            bool duplicate = false;
            for (std::size_t prior = 0; prior < index; ++prior)
                if (mBindings[prior].lease.texture == resource) { duplicate = true; break; }
            if (duplicate) continue;
            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition = {resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
            list->ResourceBarrier(1, &barrier);
        }
    }
public:
    static constexpr std::size_t maxSources = 16;
    NativeFinalizedTextureBindings() = default;
    NativeFinalizedTextureBindings(const NativeFinalizedTextureBindings&) = delete;
    NativeFinalizedTextureBindings& operator=(const NativeFinalizedTextureBindings&) = delete;
    ~NativeFinalizedTextureBindings() { abandon(); }
    NativeFinalizedTextureBindings(NativeFinalizedTextureBindings&& other) noexcept
        : mStream(std::exchange(other.mStream, nullptr)), mQueueIdentity(std::move(other.mQueueIdentity)),
          mDeviceIdentity(std::move(other.mDeviceIdentity)), mBindings(std::move(other.mBindings)),
          mEpoch(std::exchange(other.mEpoch, 0)), mGeneration(std::exchange(other.mGeneration, 0)),
          mReservation(std::exchange(other.mReservation, 0)),
          mSamplingPolicy(std::exchange(other.mSamplingPolicy, NativeFinalizedSamplingPolicy::PreserveCaptured)),
          mExecutionPossible(std::exchange(other.mExecutionPossible, false)),
          mSubmissionSucceeded(std::exchange(other.mSubmissionSucceeded, false)) {}
    NativeFinalizedTextureBindings& operator=(NativeFinalizedTextureBindings&& other) noexcept
    {
        if (this != &other)
        {
            abandon();
            mStream = std::exchange(other.mStream, nullptr);
            mQueueIdentity = std::move(other.mQueueIdentity); mDeviceIdentity = std::move(other.mDeviceIdentity);
            mBindings = std::move(other.mBindings);
            mEpoch = std::exchange(other.mEpoch, 0); mGeneration = std::exchange(other.mGeneration, 0);
            mReservation = std::exchange(other.mReservation, 0);
            mSamplingPolicy = std::exchange(other.mSamplingPolicy, NativeFinalizedSamplingPolicy::PreserveCaptured);
            mExecutionPossible = std::exchange(other.mExecutionPossible, false);
            mSubmissionSucceeded = std::exchange(other.mSubmissionSucceeded, false);
        }
        return *this;
    }
    HRESULT create(NativeFinalizedTextureStream& stream, ID3D12CommandQueue* consumerQueue,
        std::uint64_t epoch, std::uint64_t actualCallerReservation,
        const std::vector<SkyTextureSnapshot>& sources,
        NativeFinalizedSamplingPolicy samplingPolicy = NativeFinalizedSamplingPolicy::PreserveCaptured) noexcept
    {
        if (created()) return E_UNEXPECTED;
        if (!consumerQueue || consumerQueue->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_DIRECT ||
            !epoch || epoch == completionInvalidValue || !actualCallerReservation ||
            actualCallerReservation == completionInvalidValue || sources.empty() || sources.size() > maxSources ||
            !validNativeFinalizedSamplingPolicy(samplingPolicy))
            return E_INVALIDARG;
        // Reject the whole policy/source combination BEFORE any acquire can
        // record a DIRECT consumer hold. Source metadata remains immutable.
        for (const auto& source : sources)
            if (!nativeFinalizedSamplingSupportsFilter(samplingPolicy, source.filter)) return E_INVALIDARG;
        const auto stats = stream.telemetry();
        if (FAILED(stream.failureReason())) return stream.failureReason();
        if (stats.epoch != epoch || !stats.generation || stats.closing || stats.poisoned ||
            actualCallerReservation <= stats.completedDirectValue) return E_INVALIDARG;
        try
        {
            NativeFinalizedTextureBindings candidate;
            Microsoft::WRL::ComPtr<ID3D12Device> queueDevice;
            HRESULT hr = consumerQueue->QueryInterface(IID_PPV_ARGS(&candidate.mQueueIdentity));
            if (SUCCEEDED(hr)) hr = consumerQueue->GetDevice(IID_PPV_ARGS(&queueDevice));
            if (SUCCEEDED(hr)) hr = queueDevice.As(&candidate.mDeviceIdentity);
            if (FAILED(hr)) return hr;
            candidate.mBindings.resize(sources.size()); // All container allocations precede acquisitions.
            for (std::size_t index = 0; index < sources.size(); ++index)
            {
                const auto& source = sources[index];
                if (source.validate() != SkyTextureCheck::Ready || source.format != SkyTextureFormat::LinearRGBA8 ||
                    source.mips.size() != 1) return E_INVALIDARG;
                auto& binding = candidate.mBindings[index];
                binding.resource = source.resource; binding.revision = source.revision;
                binding.sourceHash = skyTextureContentRevision(source);
                for (std::size_t prior = 0; prior < index; ++prior)
                    if (candidate.mBindings[prior].resource == binding.resource &&
                        (candidate.mBindings[prior].revision != binding.revision ||
                         candidate.mBindings[prior].sourceHash != binding.sourceHash)) return E_INVALIDARG;
            }
            for (std::size_t index = 0; index < sources.size(); ++index)
            {
                const auto& source = sources[index]; auto& binding = candidate.mBindings[index];
                const auto current = stream.lookup(source.resource, epoch);
                if (current.generation != stats.generation || current.epoch != epoch) return E_ABORT;
                bool duplicate = false;
                for (std::size_t prior = 0; prior < index; ++prior)
                    if (candidate.mBindings[prior].resource == binding.resource)
                    { binding.lease = candidate.mBindings[prior].lease; duplicate = true; break; }
                if (!duplicate)
                {
                    hr = stream.acquire(source.resource, epoch, actualCallerReservation, binding.lease);
                    if (hr != S_OK) return hr == S_FALSE ? E_PENDING : hr;
                }
                // Budget fallback N is valid stream behavior, but never the
                // exact N+1 requested by this immutable draw packet.
                if (binding.lease.version != source.revision) return E_PENDING;
                if (!binding.lease.valid() || binding.lease.deviceEpoch != epoch ||
                    binding.lease.resourceId != source.resource || binding.lease.fenceValue != actualCallerReservation ||
                    binding.lease.pendingUpload) return E_INVALIDARG;
                Microsoft::WRL::ComPtr<ID3D12Device> textureDevice;
                Microsoft::WRL::ComPtr<IUnknown> textureIdentity;
                hr = binding.lease.texture->GetDevice(IID_PPV_ARGS(&textureDevice));
                if (SUCCEEDED(hr)) hr = textureDevice.As(&textureIdentity);
                if (FAILED(hr)) return hr;
                if (textureIdentity.Get() != candidate.mDeviceIdentity.Get()) return E_INVALIDARG;
                NativeTextureMipLayout layout;
                if (!makeNativeTextureMipLayout(source.mips[0].width, source.mips[0].height,
                    NativeTextureMipMode::FullChainAreaBox, layout)) return E_INVALIDARG;
                const auto desc = binding.lease.texture->GetDesc();
                const auto& srv = binding.lease.srv;
                const auto sampler = sourceSampler(source, layout.count);
                if (desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.DepthOrArraySize != 1 ||
                    desc.Width != source.mips[0].width || desc.Height != source.mips[0].height ||
                    desc.MipLevels != layout.count || desc.Format != DXGI_FORMAT_R32G32B32A32_FLOAT ||
                    desc.SampleDesc.Count != 1 || srv.Format != desc.Format ||
                    srv.ViewDimension != D3D12_SRV_DIMENSION_TEXTURE2D ||
                    srv.Shader4ComponentMapping != D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING ||
                    srv.Texture2D.MostDetailedMip != 0 || srv.Texture2D.MipLevels != layout.count ||
                    srv.Texture2D.PlaneSlice != 0 || srv.Texture2D.ResourceMinLODClamp != 0 ||
                    std::memcmp(&binding.lease.sampler, &sampler, sizeof(sampler))) return E_INVALIDARG;
                // Cache metadata describes the EXACT captured interpretation.
                // Only this immutable draw descriptor opts into generated mips.
                binding.drawSampler = binding.lease.sampler;
                if (samplingPolicy == NativeFinalizedSamplingPolicy::GeneratedTrilinear)
                {
                    binding.drawSampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
                    binding.drawSampler.MaxLOD = static_cast<float>(layout.count - 1);
                }
            }
            candidate.mStream = &stream; candidate.mEpoch = epoch; candidate.mGeneration = stats.generation;
            candidate.mReservation = actualCallerReservation;
            candidate.mSamplingPolicy = samplingPolicy;
            hr = candidate.validForUse();
            if (hr != S_OK) return hr;
            *this = std::move(candidate); return S_OK;
        }
        catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch (...) { return E_FAIL; }
    }
    bool created() const noexcept { return mStream != nullptr; }
    NativeFinalizedTextureStream* stream() const noexcept { return mStream; }
    std::uint64_t epoch() const noexcept { return mEpoch; }
    std::uint64_t reservation() const noexcept { return mReservation; }
    std::size_t sourceCount() const noexcept { return mBindings.size(); }
    NativeFinalizedSamplingPolicy samplingPolicy() const noexcept { return mSamplingPolicy; }
    bool matchesConsumerQueue(ID3D12CommandQueue* queue) const noexcept
    {
        if (!created() || !queue || !mQueueIdentity) return false;
        Microsoft::WRL::ComPtr<IUnknown> actual;
        return SUCCEEDED(queue->QueryInterface(IID_PPV_ARGS(&actual))) && actual.Get() == mQueueIdentity.Get();
    }
    bool matchesDevice(ID3D12Device* device) const noexcept
    {
        if (!created() || !device || !mDeviceIdentity) return false;
        Microsoft::WRL::ComPtr<IUnknown> actual;
        return SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&actual))) && actual.Get() == mDeviceIdentity.Get();
    }
    bool preparedFor(const std::vector<SkyTextureSnapshot>& sources) const noexcept
    {
        if (!created() || mExecutionPossible || mSubmissionSucceeded || sources.size() != mBindings.size()) return false;
        for (std::size_t index = 0; index < sources.size(); ++index)
            if (sources[index].validate() != SkyTextureCheck::Ready ||
                sources[index].resource != mBindings[index].resource || sources[index].revision != mBindings[index].revision ||
                skyTextureContentRevision(sources[index]) != mBindings[index].sourceHash) return false;
        return true;
    }
    HRESULT validForUse() noexcept
    {
        if (!created() || mExecutionPossible || mSubmissionSucceeded) return E_UNEXPECTED;
        const auto stats = mStream->telemetry();
        if (FAILED(mStream->failureReason())) return mStream->failureReason();
        // Check before touching any physical borrow: after actual retirement N
        // may have been freed even though a stale descriptor packet still exists.
        if (stats.epoch != mEpoch || stats.generation != mGeneration || stats.closing ||
            stats.completedDirectValue >= mReservation) return E_ABORT;
        for (const auto& binding : mBindings)
        {
            const auto current = mStream->lookup(binding.resource, mEpoch);
            if (FAILED(mStream->failureReason())) return mStream->failureReason();
            if (current.epoch != mEpoch || current.generation != mGeneration ||
                (current.reason != TextureCopyMiss::Ready && current.reason != TextureCopyMiss::PendingCopy &&
                 current.reason != TextureCopyMiss::PendingAdmission)) return E_ABORT;
            // N+1 may now be published. Keep exact pre-acquired N; never compare
            // its pointer/revision against a fresh cache acquire or publication.
        }
        return S_OK;
    }
    // Metadata/physical borrow only, valid until the caller's actual reservation
    // retires. No additional COM or allocation-charge ownership is manufactured.
    HRESULT textureView(std::size_t index, NativeCachedTextureLease& output) const noexcept
    {
        output = {};
        if (!created() || index >= mBindings.size()) return E_INVALIDARG;
        output = mBindings[index].lease; return S_OK;
    }
    // Effective packet-local draw sampler, separate from the unchanged raw
    // cache lease above. Every other captured sampler field is preserved.
    HRESULT drawSampler(std::size_t index, D3D12_SAMPLER_DESC& output) const noexcept
    {
        output = {};
        if (!created() || index >= mBindings.size()) return E_INVALIDARG;
        output = mBindings[index].drawSampler; return S_OK;
    }
    void beginReads(ID3D12GraphicsCommandList* list) const noexcept
    { transition(list, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE); }
    void endReads(ID3D12GraphicsCommandList* list) const noexcept
    { transition(list, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON); }
    void executionPossible() noexcept { if (created()) mExecutionPossible = true; }
    HRESULT submissionSucceeded() noexcept
    {
        if (!created()) return S_OK;
        if (!mExecutionPossible || mSubmissionSucceeded) return E_UNEXPECTED;
        mSubmissionSucceeded = true; mExecutionPossible = false; return S_OK;
    }
    void poison(HRESULT reason) noexcept
    { if (mStream) mStream->poisonUncertainSubmission(reason); }
};
}
