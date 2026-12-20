// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Opaque completed GPU output and lifetime-wide allocation accounting.
// A token is minted only by NativeTextureFinalizer after observed completion.
#pragma once
#include "firedodo_native_completion.h"
#include "firedodo_native_sky_texture.h"
#include "firedodo_native_texture_mip_policy.h"
#include <d3d12.h>
#include <wrl/client.h>
#include <atomic>
#include <cstdint>
#include <memory>
#include <utility>

namespace firedodo_native
{
enum class NativeTextureConversion : unsigned { LinearRGBA8ToRGBA32F = 1 };

struct NativeTextureFinalizePlan
{
    NativeTextureConversion conversion = NativeTextureConversion::LinearRGBA8ToRGBA32F;
    NativeTextureMipMode mipMode = NativeTextureMipMode::SingleLevel;
    bool valid() const noexcept
    { return conversion == NativeTextureConversion::LinearRGBA8ToRGBA32F && validNativeTextureMipMode(mipMode); }
};

struct NativeTextureFinalizeTicket
{
    std::uint64_t owner = 0, deviceEpoch = 0, serial = 0;
    std::uint64_t resource = 0, revision = 0;
    bool valid() const noexcept
    {
        return owner && owner != completionInvalidValue && deviceEpoch && deviceEpoch != completionInvalidValue &&
            serial && serial != completionInvalidValue && resource && revision;
    }
};

struct NativeFinalizedTextureInfo
{
    std::uint64_t owner = 0, deviceEpoch = 0, serial = 0;
    std::uint64_t resource = 0, revision = 0, sourceResource = 0, sourceRevision = 0;
    NativeTextureConversion conversion = NativeTextureConversion::LinearRGBA8ToRGBA32F;
    NativeTextureMipMode mipMode = NativeTextureMipMode::SingleLevel;
    SkyTextureFormat format = SkyTextureFormat::LinearRGBA32F;
    SkyTextureRole role = SkyTextureRole::Environment;
    SkyTextureWrap wrapU = SkyTextureWrap::Clamp, wrapV = SkyTextureWrap::Clamp;
    SkyTextureFilter filter = SkyTextureFilter::Linear;
    std::uint32_t width = 0, height = 0, mipLevels = 1;
    std::uint64_t logicalBytes = 0, allocationBytes = 0;
    CompletionPoint completion{}; // Historical observed producer completion, never a DIRECT scalar.
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
};

namespace finalized_texture_detail
{
struct BudgetSnapshot
{
    std::uint64_t residentBytes = 0, peakBytes = 0;
    std::uint32_t liveOutputs = 0;
};

// One producer reserves; last-reference releases may happen on another thread.
// The independent counters are conservative during a reservation/release:
// count is reserved first and released last. No GPU completion is inferred here.
struct BudgetLedger
{
    const std::uint64_t maxBytes;
    const std::uint32_t maxOutputs;
    std::atomic<std::uint64_t> residentBytes{0}, peakBytes{0};
    std::atomic<std::uint32_t> liveOutputs{0};

    BudgetLedger(std::uint64_t bytes, std::uint32_t outputs) noexcept : maxBytes(bytes), maxOutputs(outputs) {}
    bool valid() const noexcept { return maxBytes && maxBytes != completionInvalidValue && maxOutputs; }
    HRESULT reserve(std::uint64_t bytes) noexcept
    {
        if (!valid() || !bytes || bytes == completionInvalidValue) return E_INVALIDARG;
        if (bytes > maxBytes) return E_OUTOFMEMORY;
        auto count = liveOutputs.load(std::memory_order_relaxed);
        for (;;)
        {
            if (count >= maxOutputs) return S_FALSE;
            if (liveOutputs.compare_exchange_weak(count, count + 1, std::memory_order_relaxed)) break;
        }
        auto current = residentBytes.load(std::memory_order_relaxed);
        for (;;)
        {
            if (current > maxBytes || bytes > maxBytes - current)
            {
                liveOutputs.fetch_sub(1, std::memory_order_relaxed);
                return S_FALSE;
            }
            if (residentBytes.compare_exchange_weak(current, current + bytes, std::memory_order_relaxed)) break;
        }
        const auto reserved = current + bytes;
        auto peak = peakBytes.load(std::memory_order_relaxed);
        while (peak < reserved && !peakBytes.compare_exchange_weak(peak, reserved, std::memory_order_relaxed)) {}
        return S_OK;
    }
    void release(std::uint64_t bytes) noexcept
    {
        residentBytes.fetch_sub(bytes, std::memory_order_relaxed);
        liveOutputs.fetch_sub(1, std::memory_order_relaxed);
    }
    BudgetSnapshot snapshot() const noexcept
    {
        return {residentBytes.load(std::memory_order_relaxed), peakBytes.load(std::memory_order_relaxed),
            liveOutputs.load(std::memory_order_relaxed)};
    }
};

class BudgetCharge
{
    std::shared_ptr<BudgetLedger> mLedger;
    std::uint64_t mBytes = 0;
public:
    BudgetCharge() = default;
    BudgetCharge(const BudgetCharge&) = delete;
    BudgetCharge& operator=(const BudgetCharge&) = delete;
    BudgetCharge(BudgetCharge&& other) noexcept
        : mLedger(std::move(other.mLedger)), mBytes(std::exchange(other.mBytes, 0)) {}
    BudgetCharge& operator=(BudgetCharge&& other) noexcept
    {
        if (this != &other) { reset(); mLedger = std::move(other.mLedger); mBytes = std::exchange(other.mBytes, 0); }
        return *this;
    }
    ~BudgetCharge() { reset(); }
    HRESULT acquire(const std::shared_ptr<BudgetLedger>& ledger, std::uint64_t bytes) noexcept
    {
        if (mLedger || mBytes) return E_UNEXPECTED;
        if (!ledger) return E_INVALIDARG;
        const auto hr = ledger->reserve(bytes);
        if (hr == S_OK) { mLedger = ledger; mBytes = bytes; }
        return hr;
    }
    void reset() noexcept
    {
        if (mLedger) mLedger->release(mBytes);
        mLedger.reset(); mBytes = 0;
    }
    std::uint64_t bytes() const noexcept { return mBytes; }
    bool valid() const noexcept { return mLedger && mBytes; }
};

// Used by real output Data and CPU destruction-order probes. Default reverse
// member destruction releases the physical resource BEFORE its allocation charge.
template<class Resource> struct ChargedResource
{
    BudgetCharge charge;
    Resource resource;
    ChargedResource() = default;
    ChargedResource(const ChargedResource&) = delete;
    ChargedResource& operator=(const ChargedResource&) = delete;
    ChargedResource(ChargedResource&&) = delete;
    ChargedResource& operator=(ChargedResource&&) = delete;
};
}

class NativeTextureFinalizer;
class NativeFinalizedTexture
{
    template<class T> using Com = Microsoft::WRL::ComPtr<T>;
    struct Data
    {
        finalized_texture_detail::ChargedResource<Com<ID3D12Resource>> owned;
        Com<IUnknown> deviceIdentity;
        NativeFinalizedTextureInfo info;
        bool completed = false;
    };
    std::shared_ptr<const Data> mData;
    explicit NativeFinalizedTexture(std::shared_ptr<const Data> data) noexcept : mData(std::move(data)) {}
    friend class NativeTextureFinalizer;
public:
    NativeFinalizedTexture() = default;
    void reset() noexcept { mData.reset(); }
    bool valid() const noexcept
    {
        if (!mData || !mData->completed || !mData->owned.resource || !mData->owned.charge.valid()) return false;
        const auto& i = mData->info;
        NativeTextureMipLayout layout;
        if (!makeNativeTextureMipLayout(i.width, i.height, i.mipMode, layout)) return false;
        return NativeTextureFinalizeTicket{i.owner,i.deviceEpoch,i.serial,i.resource,i.revision}.valid() &&
            i.sourceResource && i.sourceRevision && i.mipLevels == layout.count && i.format == SkyTextureFormat::LinearRGBA32F &&
            i.conversion == NativeTextureConversion::LinearRGBA8ToRGBA32F &&
            i.logicalBytes == layout.logicalBytes &&
            i.allocationBytes == mData->owned.charge.bytes() && i.allocationBytes >= i.logicalBytes &&
            i.completion.valid() && i.completion.timeline.deviceEpoch == i.deviceEpoch &&
            i.completion.timeline.kind == QueueKind::Compute && i.state == D3D12_RESOURCE_STATE_COMMON;
    }
    const NativeFinalizedTextureInfo& info() const noexcept
    {
        static const NativeFinalizedTextureInfo empty{};
        return mData ? mData->info : empty;
    }
    ID3D12Resource* resource() const noexcept { return valid() ? mData->owned.resource.Get() : nullptr; }
    bool matchesDevice(ID3D12Device* device) const noexcept
    {
        if (!valid() || !device) return false;
        Com<IUnknown> identity;
        return SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&identity))) && identity.Get() == mData->deviceIdentity.Get();
    }
    bool samePublication(const NativeFinalizedTexture& other) const noexcept
    { return mData && mData == other.mData; }
    D3D12_SHADER_RESOURCE_VIEW_DESC srv() const noexcept
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC result{};
        if (!valid()) return result;
        result.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
        result.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        result.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        result.Texture2D.MipLevels = mData->info.mipLevels;
        return result;
    }
};
}
