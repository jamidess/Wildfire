// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#if !defined(_WIN32)
#error firedodo_native_resource_arena.h requires Windows D3D12 headers
#endif

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace firedodo_native
{
enum class NativeArenaCheck : unsigned
{
    Ready = 0,
    InvalidArgument,
    Poisoned,
    DeviceMismatch,
    DeviceEpochMismatch,
    FenceOrderRegression,
    UploadBudgetExhausted,
    CbvBudgetExhausted,
    SrvDescriptorBudgetExhausted,
    SamplerDescriptorBudgetExhausted,
};

inline const char* nativeArenaCheckName(NativeArenaCheck check) noexcept
{
    switch (check)
    {
    case NativeArenaCheck::Ready: return "Ready";
    case NativeArenaCheck::InvalidArgument: return "InvalidArgument";
    case NativeArenaCheck::Poisoned: return "Poisoned";
    case NativeArenaCheck::DeviceMismatch: return "DeviceMismatch";
    case NativeArenaCheck::DeviceEpochMismatch: return "DeviceEpochMismatch";
    case NativeArenaCheck::FenceOrderRegression: return "FenceOrderRegression";
    case NativeArenaCheck::UploadBudgetExhausted: return "UploadBudgetExhausted";
    case NativeArenaCheck::CbvBudgetExhausted: return "CbvBudgetExhausted";
    case NativeArenaCheck::SrvDescriptorBudgetExhausted: return "SrvDescriptorBudgetExhausted";
    case NativeArenaCheck::SamplerDescriptorBudgetExhausted: return "SamplerDescriptorBudgetExhausted";
    }
    return "InvalidNativeArenaCheck";
}

struct NativeResourceArenaBudget
{
    std::uint64_t uploadArenaBytes = 16ull * 1024ull * 1024ull;
    std::uint64_t cbvArenaBytes = 4ull * 1024ull * 1024ull;
    std::uint32_t srvDescriptorCapacity = 16384u;
    std::uint32_t samplerDescriptorCapacity = 2048u;
};

struct NativeUploadAllocation
{
    std::uint64_t leaseId = 0;
    ID3D12Resource* buffer = nullptr;
    std::uint64_t offsetBytes = 0;
    std::uint64_t sizeBytes = 0;
    D3D12_GPU_VIRTUAL_ADDRESS gpuAddress = 0;
    std::uint8_t* cpuPtr = nullptr;
    std::uint64_t fenceValue = 0;
    std::uint64_t deviceEpoch = 0;
};

struct NativeCbvAllocation
{
    std::uint64_t leaseId = 0;
    ID3D12Resource* buffer = nullptr;
    std::uint64_t offsetBytes = 0;
    std::uint64_t alignedSizeBytes = 0;
    D3D12_GPU_VIRTUAL_ADDRESS gpuAddress = 0;
    std::uint8_t* cpuPtr = nullptr;
    std::uint64_t fenceValue = 0;
    std::uint64_t deviceEpoch = 0;
};

struct NativeDescriptorTableAllocation
{
    std::uint64_t leaseId = 0;
    ID3D12DescriptorHeap* heap = nullptr;
    std::uint32_t startSlot = 0;
    std::uint32_t descriptorCount = 0;
    D3D12_CPU_DESCRIPTOR_HANDLE cpuBase{};
    D3D12_GPU_DESCRIPTOR_HANDLE gpuBase{};
    UINT descriptorIncrementSize = 0;
    std::uint64_t fenceValue = 0;
    std::uint64_t deviceEpoch = 0;

    D3D12_CPU_DESCRIPTOR_HANDLE cpuHandle(std::uint32_t index) const noexcept
    {
        D3D12_CPU_DESCRIPTOR_HANDLE h = cpuBase;
        h.ptr += static_cast<SIZE_T>(index) * static_cast<SIZE_T>(descriptorIncrementSize);
        return h;
    }

    D3D12_GPU_DESCRIPTOR_HANDLE gpuHandle(std::uint32_t index) const noexcept
    {
        D3D12_GPU_DESCRIPTOR_HANDLE h = gpuBase;
        h.ptr += static_cast< UINT64 >(index) * static_cast< UINT64 >(descriptorIncrementSize);
        return h;
    }
};

struct NativeResourceArenaStats
{
    std::uint64_t deviceEpoch = 0;
    std::uint64_t completedFenceValue = 0;

    std::uint64_t uploadArenaCapacityBytes = 0;
    std::uint64_t uploadInFlightBytes = 0;
    std::uint64_t uploadPeakInFlightBytes = 0;
    std::uint64_t uploadTotalAllocatedBytes = 0;
    std::uint64_t uploadAllocationCount = 0;
    std::uint64_t uploadReusedSlices = 0;

    std::uint64_t cbvArenaCapacityBytes = 0;
    std::uint64_t cbvInFlightBytes = 0;
    std::uint64_t cbvPeakInFlightBytes = 0;
    std::uint64_t cbvTotalAllocatedBytes = 0;
    std::uint64_t cbvAllocationCount = 0;
    std::uint64_t cbvReusedSlices = 0;

    std::uint32_t srvCapacity = 0;
    std::uint32_t srvInFlight = 0;
    std::uint32_t srvPeakInFlight = 0;
    std::uint64_t srvAllocationCount = 0;
    std::uint64_t srvReusedTables = 0;

    std::uint32_t samplerCapacity = 0;
    std::uint32_t samplerInFlight = 0;
    std::uint32_t samplerPeakInFlight = 0;
    std::uint64_t samplerAllocationCount = 0;
    std::uint64_t samplerReusedTables = 0;

    std::uint64_t committedBackingAllocations = 0;
    std::uint64_t persistentGpuBackingBytes = 0;
    std::uint64_t delayedLeaseExtensions = 0;
    std::uint64_t budgetExhaustionCount = 0;
};

class NativeResourceArena
{
    template <typename T>
    using Com = Microsoft::WRL::ComPtr<T>;

    struct RangeLease
    {
        std::uint64_t leaseId = 0;
        std::uint64_t offset = 0;
        std::uint64_t size = 0;
        std::uint64_t fenceValue = 0;
    };

    struct RangeTrack
    {
        std::uint64_t capacity = 0;
        std::uint64_t cursor = 0;
        std::uint64_t retiredHighWater = 0;
        bool hasWrappedAndRetired = false;
        std::vector<RangeLease> active;
        std::vector<RangeLease> retiredRanges;

        void reset(std::uint64_t cap)
        {
            capacity = cap;
            cursor = 0;
            retiredHighWater = 0;
            hasWrappedAndRetired = false;
            active.clear();
            retiredRanges.clear();
        }

        void retireCompleted(std::uint64_t completedFence)
        {
            bool addedRetired = false;
            auto it = active.begin();
            while (it != active.end())
            {
                if (it->fenceValue <= completedFence)
                {
                    retiredHighWater = std::max(retiredHighWater, it->offset + it->size);
                    retiredRanges.push_back(*it);
                    addedRetired = true;
                    it = active.erase(it);
                }
                else
                {
                    ++it;
                }
            }
            if (addedRetired && retiredRanges.size() > 1)
            {
                std::sort(retiredRanges.begin(), retiredRanges.end(),
                    [](const RangeLease& a, const RangeLease& b) noexcept {
                        return a.offset < b.offset;
                    });
                std::size_t writeIdx = 0;
                for (std::size_t i = 1; i < retiredRanges.size(); ++i)
                {
                    auto& prev = retiredRanges[writeIdx];
                    const auto& curr = retiredRanges[i];
                    const std::uint64_t prevEnd = prev.offset + prev.size;
                    const std::uint64_t currEnd = curr.offset + curr.size;
                    if (curr.offset <= prevEnd)
                    {
                        if (currEnd > prevEnd)
                            prev.size = currEnd - prev.offset;
                        prev.fenceValue = std::max(prev.fenceValue, curr.fenceValue);
                    }
                    else
                    {
                        ++writeIdx;
                        if (writeIdx != i)
                            retiredRanges[writeIdx] = curr;
                    }
                }
                retiredRanges.resize(writeIdx + 1);
            }
            if (active.empty())
            {
                cursor = 0;
            }
        }

        std::uint64_t inFlightUnits() const noexcept
        {
            std::uint64_t sum = 0;
            for (const auto& l : active) sum += l.size;
            return sum;
        }

        static bool rangesOverlap(
            std::uint64_t aStart, std::uint64_t aSize,
            std::uint64_t bStart, std::uint64_t bSize) noexcept
        {
            return (aStart < bStart + bSize) && (bStart < aStart + aSize);
        }

        bool overlapsActive(std::uint64_t start, std::uint64_t size) const noexcept
        {
            for (const auto& l : active)
            {
                if (rangesOverlap(start, size, l.offset, l.size))
                    return true;
            }
            return false;
        }

        bool overlapsPreviouslyRetired(std::uint64_t start, std::uint64_t size) const noexcept
        {
            if (start < retiredHighWater) return true;
            for (const auto& r : retiredRanges)
            {
                if (rangesOverlap(start, size, r.offset, r.size))
                    return true;
            }
            return false;
        }

        static std::uint64_t alignUp(std::uint64_t value, std::uint64_t alignment) noexcept
        {
            if (alignment <= 1) return value;
            const std::uint64_t mask = alignment - 1;
            return (value + mask) & ~mask;
        }

        bool allocate(
            std::uint64_t size,
            std::uint64_t alignment,
            std::uint64_t leaseId,
            std::uint64_t fenceValue,
            std::uint64_t& outOffset,
            bool& outReusedRetiredRange)
        {
            outOffset = 0;
            outReusedRetiredRange = false;
            if (size == 0 || size > capacity) return false;

            std::vector<std::uint64_t> candidates;
            candidates.reserve(active.size() + 2);
            const std::uint64_t alignedCursor = alignUp(cursor, alignment);
            if (alignedCursor + size <= capacity)
                candidates.push_back(alignedCursor);
            candidates.push_back(0);
            for (const auto& l : active)
            {
                const std::uint64_t after = alignUp(l.offset + l.size, alignment);
                if (after + size <= capacity)
                    candidates.push_back(after);
            }

            for (std::uint64_t cand : candidates)
            {
                if (cand + size > capacity) continue;
                if (!overlapsActive(cand, size))
                {
                    outOffset = cand;
                    outReusedRetiredRange = overlapsPreviouslyRetired(cand, size);
                    active.push_back({leaseId, cand, size, fenceValue});
                    cursor = (cand + size < capacity) ? (cand + size) : 0;
                    return true;
                }
            }
            return false;
        }

        bool extendFence(std::uint64_t leaseId, std::uint64_t delayedFenceValue) noexcept
        {
            for (auto& l : active)
            {
                if (l.leaseId == leaseId)
                {
                    if (delayedFenceValue < l.fenceValue) return false;
                    l.fenceValue = delayedFenceValue;
                    return true;
                }
            }
            return false;
        }

        bool releaseFenceHold(
            std::uint64_t leaseId,
            std::uint64_t holdFenceValue,
            std::uint64_t finalFenceValue) noexcept
        {
            for (auto& l : active)
            {
                if (l.leaseId == leaseId && l.fenceValue == holdFenceValue)
                {
                    l.fenceValue = finalFenceValue;
                    return true;
                }
            }
            return false;
        }

        std::size_t discardUnsubmitted(std::uint64_t unsubmittedFenceValue) noexcept
        {
            std::size_t removed = 0;
            for (auto it = active.begin(); it != active.end();)
            {
                if (it->fenceValue == unsubmittedFenceValue)
                {
                    it = active.erase(it);
                    ++removed;
                }
                else
                {
                    ++it;
                }
            }
            if (active.empty())
            {
                cursor = 0;
            }
            return removed;
        }
    };

    Com<ID3D12Device> mDevice;
    LUID mAdapterLuid{};
    NativeResourceArenaBudget mBudget{};
    NativeResourceArenaStats mStats{};

    Com<ID3D12Resource> mUploadBuffer;
    std::uint8_t* mUploadCpuBase = nullptr;
    D3D12_GPU_VIRTUAL_ADDRESS mUploadGpuBase = 0;
    RangeTrack mUploadTrack;

    Com<ID3D12Resource> mCbvBuffer;
    std::uint8_t* mCbvCpuBase = nullptr;
    D3D12_GPU_VIRTUAL_ADDRESS mCbvGpuBase = 0;
    RangeTrack mCbvTrack;

    Com<ID3D12DescriptorHeap> mSrvHeap;
    D3D12_CPU_DESCRIPTOR_HANDLE mSrvCpuBase{};
    D3D12_GPU_DESCRIPTOR_HANDLE mSrvGpuBase{};
    UINT mSrvStep = 0;
    RangeTrack mSrvTrack;

    Com<ID3D12DescriptorHeap> mSamplerHeap;
    D3D12_CPU_DESCRIPTOR_HANDLE mSamplerCpuBase{};
    D3D12_GPU_DESCRIPTOR_HANDLE mSamplerGpuBase{};
    UINT mSamplerStep = 0;
    RangeTrack mSamplerTrack;

    std::uint64_t mNextLeaseId = 1;
    bool mPoisoned = false;

    void unmapBuffers() noexcept
    {
        if (mUploadBuffer && mUploadCpuBase)
        {
            mUploadBuffer->Unmap(0, nullptr);
            mUploadCpuBase = nullptr;
        }
        if (mCbvBuffer && mCbvCpuBase)
        {
            mCbvBuffer->Unmap(0, nullptr);
            mCbvCpuBase = nullptr;
        }
    }

    static HRESULT createMappedUploadBuffer(
        ID3D12Device* device,
        std::uint64_t byteSize,
        Com<ID3D12Resource>& outResource,
        std::uint8_t*& outCpuPtr,
        D3D12_GPU_VIRTUAL_ADDRESS& outGpuAddr)
    {
        outResource.Reset();
        outCpuPtr = nullptr;
        outGpuAddr = 0;

        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = byteSize;
        desc.Height = 1;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.SampleDesc.Count = 1;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        HRESULT hr = device->CreateCommittedResource(
            &heap, D3D12_HEAP_FLAG_NONE, &desc,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&outResource));
        if (FAILED(hr)) return hr;

        void* mapped = nullptr;
        const D3D12_RANGE readRange{0, 0};
        hr = outResource->Map(0, &readRange, &mapped);
        if (FAILED(hr) || !mapped)
        {
            outResource.Reset();
            return FAILED(hr) ? hr : E_FAIL;
        }
        outCpuPtr = static_cast<std::uint8_t*>(mapped);
        outGpuAddr = outResource->GetGPUVirtualAddress();
        return S_OK;
    }

    void refreshInFlightMetrics() noexcept
    {
        mStats.uploadInFlightBytes = mUploadTrack.inFlightUnits();
        mStats.uploadPeakInFlightBytes = std::max(
            mStats.uploadPeakInFlightBytes, mStats.uploadInFlightBytes);

        mStats.cbvInFlightBytes = mCbvTrack.inFlightUnits();
        mStats.cbvPeakInFlightBytes = std::max(
            mStats.cbvPeakInFlightBytes, mStats.cbvInFlightBytes);

        mStats.srvInFlight = static_cast<std::uint32_t>(mSrvTrack.inFlightUnits());
        mStats.srvPeakInFlight = std::max(mStats.srvPeakInFlight, mStats.srvInFlight);

        mStats.samplerInFlight = static_cast<std::uint32_t>(mSamplerTrack.inFlightUnits());
        mStats.samplerPeakInFlight = std::max(mStats.samplerPeakInFlight, mStats.samplerInFlight);
    }

public:
    static constexpr std::uint64_t invalidFenceValue = ~std::uint64_t{0};

    ~NativeResourceArena()
    {
        unmapBuffers();
    }

    HRESULT initialize(
        ID3D12Device* device,
        std::uint64_t deviceEpoch = 1,
        const NativeResourceArenaBudget& budget = {},
        NativeArenaCheck* outCheck = nullptr)
    {
        const auto setCheck = [&](NativeArenaCheck c, HRESULT hr) {
            if (outCheck) *outCheck = c;
            return hr;
        };

        unmapBuffers();
        mDevice.Reset();
        mUploadBuffer.Reset();
        mCbvBuffer.Reset();
        mSrvHeap.Reset();
        mSamplerHeap.Reset();
        mStats = {};
        mPoisoned = false;

        if (!device || deviceEpoch == 0 ||
            budget.uploadArenaBytes < 512 ||
            budget.cbvArenaBytes < 256 ||
            budget.srvDescriptorCapacity == 0 ||
            budget.samplerDescriptorCapacity == 0)
        {
            return setCheck(NativeArenaCheck::InvalidArgument, E_INVALIDARG);
        }

        const std::uint64_t alignedCbvCap = RangeTrack::alignUp(budget.cbvArenaBytes, 256);

        HRESULT hr = createMappedUploadBuffer(
            device, budget.uploadArenaBytes, mUploadBuffer, mUploadCpuBase, mUploadGpuBase);
        if (FAILED(hr)) return setCheck(NativeArenaCheck::UploadBudgetExhausted, hr);

        hr = createMappedUploadBuffer(
            device, alignedCbvCap, mCbvBuffer, mCbvCpuBase, mCbvGpuBase);
        if (FAILED(hr))
        {
            unmapBuffers();
            mUploadBuffer.Reset();
            return setCheck(NativeArenaCheck::CbvBudgetExhausted, hr);
        }

        D3D12_DESCRIPTOR_HEAP_DESC srvDesc{};
        srvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        srvDesc.NumDescriptors = budget.srvDescriptorCapacity;
        srvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr = device->CreateDescriptorHeap(&srvDesc, IID_PPV_ARGS(&mSrvHeap));
        if (FAILED(hr))
        {
            unmapBuffers();
            mUploadBuffer.Reset();
            mCbvBuffer.Reset();
            return setCheck(NativeArenaCheck::SrvDescriptorBudgetExhausted, hr);
        }

        D3D12_DESCRIPTOR_HEAP_DESC sampDesc{};
        sampDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
        sampDesc.NumDescriptors = budget.samplerDescriptorCapacity;
        sampDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr = device->CreateDescriptorHeap(&sampDesc, IID_PPV_ARGS(&mSamplerHeap));
        if (FAILED(hr))
        {
            unmapBuffers();
            mUploadBuffer.Reset();
            mCbvBuffer.Reset();
            mSrvHeap.Reset();
            return setCheck(NativeArenaCheck::SamplerDescriptorBudgetExhausted, hr);
        }

        mDevice = device;
        mAdapterLuid = device->GetAdapterLuid();
        mBudget = budget;
        mBudget.cbvArenaBytes = alignedCbvCap;

        mSrvCpuBase = mSrvHeap->GetCPUDescriptorHandleForHeapStart();
        mSrvGpuBase = mSrvHeap->GetGPUDescriptorHandleForHeapStart();
        mSrvStep = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

        mSamplerCpuBase = mSamplerHeap->GetCPUDescriptorHandleForHeapStart();
        mSamplerGpuBase = mSamplerHeap->GetGPUDescriptorHandleForHeapStart();
        mSamplerStep = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);

        mUploadTrack.reset(mBudget.uploadArenaBytes);
        mCbvTrack.reset(mBudget.cbvArenaBytes);
        mSrvTrack.reset(mBudget.srvDescriptorCapacity);
        mSamplerTrack.reset(mBudget.samplerDescriptorCapacity);

        mStats.deviceEpoch = deviceEpoch;
        mStats.uploadArenaCapacityBytes = mBudget.uploadArenaBytes;
        mStats.cbvArenaCapacityBytes = mBudget.cbvArenaBytes;
        mStats.srvCapacity = mBudget.srvDescriptorCapacity;
        mStats.samplerCapacity = mBudget.samplerDescriptorCapacity;
        mStats.committedBackingAllocations = 4; // 1 upload + 1 cbv + 1 srv heap + 1 sampler heap
        mStats.persistentGpuBackingBytes = mBudget.uploadArenaBytes + mBudget.cbvArenaBytes;

        return setCheck(NativeArenaCheck::Ready, S_OK);
    }

    bool valid() const noexcept { return mDevice != nullptr && !mPoisoned; }
    std::uint64_t deviceEpoch() const noexcept { return mStats.deviceEpoch; }
    std::uint64_t completedFenceValue() const noexcept { return mStats.completedFenceValue; }
    const NativeResourceArenaStats& stats() const noexcept { return mStats; }
    ID3D12DescriptorHeap* srvHeap() const noexcept { return mSrvHeap.Get(); }
    ID3D12DescriptorHeap* samplerHeap() const noexcept { return mSamplerHeap.Get(); }
    ID3D12Resource* uploadBuffer() const noexcept { return mUploadBuffer.Get(); }
    ID3D12Resource* cbvBuffer() const noexcept { return mCbvBuffer.Get(); }

    HRESULT validateContext(
        ID3D12Device* device,
        std::uint64_t expectedDeviceEpoch,
        NativeArenaCheck* outCheck = nullptr) const noexcept
    {
        const auto setCheck = [&](NativeArenaCheck c, HRESULT hr) {
            if (outCheck) *outCheck = c;
            return hr;
        };
        if (!mDevice || mPoisoned) return setCheck(NativeArenaCheck::Poisoned, E_UNEXPECTED);
        if (!device || device != mDevice.Get())
            return setCheck(NativeArenaCheck::DeviceMismatch, E_INVALIDARG);
        if (expectedDeviceEpoch != mStats.deviceEpoch)
            return setCheck(NativeArenaCheck::DeviceEpochMismatch, DXGI_ERROR_DEVICE_REMOVED);
        return setCheck(NativeArenaCheck::Ready, S_OK);
    }

    bool poisoned() const noexcept { return mPoisoned; }
    void poison() noexcept { mPoisoned = true; }

    std::size_t activeSliceCount() const noexcept
    {
        return mUploadTrack.active.size() +
            mCbvTrack.active.size() +
            mSrvTrack.active.size() +
            mSamplerTrack.active.size();
    }

    std::size_t retiredRangeIntervalCount() const noexcept
    {
        return mUploadTrack.retiredRanges.size() +
            mCbvTrack.retiredRanges.size() +
            mSrvTrack.retiredRanges.size() +
            mSamplerTrack.retiredRanges.size();
    }

    HRESULT retire(std::uint64_t completedFenceValue, NativeArenaCheck* outCheck = nullptr) noexcept
    {
        const auto setCheck = [&](NativeArenaCheck c, HRESULT hr) {
            if (outCheck) *outCheck = c;
            return hr;
        };
        if (!mDevice || mPoisoned) return setCheck(NativeArenaCheck::Poisoned, E_UNEXPECTED);
        if (completedFenceValue == invalidFenceValue)
        {
            mPoisoned = true;
            return setCheck(NativeArenaCheck::Poisoned, DXGI_ERROR_DEVICE_REMOVED);
        }
        if (completedFenceValue < mStats.completedFenceValue)
        {
            return setCheck(NativeArenaCheck::FenceOrderRegression, E_INVALIDARG);
        }
        mStats.completedFenceValue = completedFenceValue;
        mUploadTrack.retireCompleted(completedFenceValue);
        mCbvTrack.retireCompleted(completedFenceValue);
        mSrvTrack.retireCompleted(completedFenceValue);
        mSamplerTrack.retireCompleted(completedFenceValue);
        refreshInFlightMetrics();
        return setCheck(NativeArenaCheck::Ready, S_OK);
    }

    HRESULT extendConsumerFence(
        std::uint64_t leaseId,
        std::uint64_t delayedConsumerFenceValue,
        NativeArenaCheck* outCheck = nullptr) noexcept
    {
        const auto setCheck = [&](NativeArenaCheck c, HRESULT hr) {
            if (outCheck) *outCheck = c;
            return hr;
        };
        if (!mDevice || mPoisoned) return setCheck(NativeArenaCheck::Poisoned, E_UNEXPECTED);
        if (leaseId == 0 || delayedConsumerFenceValue == 0 ||
            delayedConsumerFenceValue == invalidFenceValue ||
            delayedConsumerFenceValue <= mStats.completedFenceValue)
        {
            return setCheck(NativeArenaCheck::InvalidArgument, E_INVALIDARG);
        }

        const bool matched =
            mUploadTrack.extendFence(leaseId, delayedConsumerFenceValue) ||
            mCbvTrack.extendFence(leaseId, delayedConsumerFenceValue) ||
            mSrvTrack.extendFence(leaseId, delayedConsumerFenceValue) ||
            mSamplerTrack.extendFence(leaseId, delayedConsumerFenceValue);
        if (!matched)
            return setCheck(NativeArenaCheck::InvalidArgument, E_INVALIDARG);

        ++mStats.delayedLeaseExtensions;
        return setCheck(NativeArenaCheck::Ready, S_OK);
    }

    HRESULT releaseConsumerHoldFence(
        std::uint64_t leaseId,
        std::uint64_t holdFenceValue,
        std::uint64_t finalFenceValue,
        NativeArenaCheck* outCheck = nullptr) noexcept
    {
        const auto setCheck = [&](NativeArenaCheck c, HRESULT hr) {
            if (outCheck) *outCheck = c;
            return hr;
        };
        if (!mDevice || mPoisoned) return setCheck(NativeArenaCheck::Poisoned, E_UNEXPECTED);
        if (leaseId == 0 || holdFenceValue == 0 || finalFenceValue == 0 ||
            finalFenceValue == invalidFenceValue)
        {
            return setCheck(NativeArenaCheck::InvalidArgument, E_INVALIDARG);
        }

        const bool matched =
            mUploadTrack.releaseFenceHold(leaseId, holdFenceValue, finalFenceValue) ||
            mCbvTrack.releaseFenceHold(leaseId, holdFenceValue, finalFenceValue) ||
            mSrvTrack.releaseFenceHold(leaseId, holdFenceValue, finalFenceValue) ||
            mSamplerTrack.releaseFenceHold(leaseId, holdFenceValue, finalFenceValue);
        if (!matched)
            return setCheck(NativeArenaCheck::InvalidArgument, E_INVALIDARG);

        return setCheck(NativeArenaCheck::Ready, S_OK);
    }

    std::size_t discardUnsubmittedFence(std::uint64_t unsubmittedFenceValue) noexcept
    {
        if (!mDevice || mPoisoned || unsubmittedFenceValue == 0 ||
            unsubmittedFenceValue <= mStats.completedFenceValue)
        {
            return 0;
        }
        const std::size_t removed =
            mUploadTrack.discardUnsubmitted(unsubmittedFenceValue) +
            mCbvTrack.discardUnsubmitted(unsubmittedFenceValue) +
            mSrvTrack.discardUnsubmitted(unsubmittedFenceValue) +
            mSamplerTrack.discardUnsubmitted(unsubmittedFenceValue);
        refreshInFlightMetrics();
        return removed;
    }

    HRESULT allocateUpload(
        std::uint64_t sizeBytes,
        std::uint64_t alignment,
        std::uint64_t fenceValue,
        NativeUploadAllocation& outAlloc,
        NativeArenaCheck* outCheck = nullptr) noexcept
    {
        outAlloc = {};
        const auto setCheck = [&](NativeArenaCheck c, HRESULT hr) {
            if (outCheck) *outCheck = c;
            return hr;
        };
        if (!mDevice || mPoisoned) return setCheck(NativeArenaCheck::Poisoned, E_UNEXPECTED);
        if (sizeBytes == 0 || fenceValue == 0 || fenceValue == invalidFenceValue ||
            fenceValue <= mStats.completedFenceValue)
        {
            return setCheck(NativeArenaCheck::InvalidArgument, E_INVALIDARG);
        }

        const std::uint64_t effectiveAlign = std::max<std::uint64_t>(alignment, 4ull);
        const std::uint64_t alignedSize = RangeTrack::alignUp(sizeBytes, effectiveAlign);
        std::uint64_t offset = 0;
        bool reused = false;
        const std::uint64_t leaseId = mNextLeaseId++;
        if (!mUploadTrack.allocate(alignedSize, effectiveAlign, leaseId, fenceValue, offset, reused))
        {
            ++mStats.budgetExhaustionCount;
            return setCheck(NativeArenaCheck::UploadBudgetExhausted, E_OUTOFMEMORY);
        }

        ++mStats.uploadAllocationCount;
        mStats.uploadTotalAllocatedBytes += alignedSize;
        if (reused) ++mStats.uploadReusedSlices;
        refreshInFlightMetrics();

        outAlloc.leaseId = leaseId;
        outAlloc.buffer = mUploadBuffer.Get();
        outAlloc.offsetBytes = offset;
        outAlloc.sizeBytes = sizeBytes;
        outAlloc.gpuAddress = mUploadGpuBase + offset;
        outAlloc.cpuPtr = mUploadCpuBase + offset;
        outAlloc.fenceValue = fenceValue;
        outAlloc.deviceEpoch = mStats.deviceEpoch;
        return setCheck(NativeArenaCheck::Ready, S_OK);
    }

    HRESULT allocateCbv(
        const void* initialData,
        std::uint64_t sizeBytes,
        std::uint64_t fenceValue,
        NativeCbvAllocation& outAlloc,
        NativeArenaCheck* outCheck = nullptr) noexcept
    {
        outAlloc = {};
        const auto setCheck = [&](NativeArenaCheck c, HRESULT hr) {
            if (outCheck) *outCheck = c;
            return hr;
        };
        if (!mDevice || mPoisoned) return setCheck(NativeArenaCheck::Poisoned, E_UNEXPECTED);
        if (sizeBytes == 0 || fenceValue == 0 || fenceValue == invalidFenceValue ||
            fenceValue <= mStats.completedFenceValue)
        {
            return setCheck(NativeArenaCheck::InvalidArgument, E_INVALIDARG);
        }

        const std::uint64_t alignedSize = RangeTrack::alignUp(sizeBytes, 256ull);
        std::uint64_t offset = 0;
        bool reused = false;
        const std::uint64_t leaseId = mNextLeaseId++;
        if (!mCbvTrack.allocate(alignedSize, 256ull, leaseId, fenceValue, offset, reused))
        {
            ++mStats.budgetExhaustionCount;
            return setCheck(NativeArenaCheck::CbvBudgetExhausted, E_OUTOFMEMORY);
        }

        std::uint8_t* dst = mCbvCpuBase + offset;
        std::memset(dst, 0, static_cast<std::size_t>(alignedSize));
        if (initialData)
            std::memcpy(dst, initialData, static_cast<std::size_t>(sizeBytes));

        ++mStats.cbvAllocationCount;
        mStats.cbvTotalAllocatedBytes += alignedSize;
        if (reused) ++mStats.cbvReusedSlices;
        refreshInFlightMetrics();

        outAlloc.leaseId = leaseId;
        outAlloc.buffer = mCbvBuffer.Get();
        outAlloc.offsetBytes = offset;
        outAlloc.alignedSizeBytes = alignedSize;
        outAlloc.gpuAddress = mCbvGpuBase + offset;
        outAlloc.cpuPtr = dst;
        outAlloc.fenceValue = fenceValue;
        outAlloc.deviceEpoch = mStats.deviceEpoch;
        return setCheck(NativeArenaCheck::Ready, S_OK);
    }

    HRESULT allocateSrvTable(
        std::uint32_t descriptorCount,
        std::uint64_t fenceValue,
        NativeDescriptorTableAllocation& outAlloc,
        NativeArenaCheck* outCheck = nullptr) noexcept
    {
        outAlloc = {};
        const auto setCheck = [&](NativeArenaCheck c, HRESULT hr) {
            if (outCheck) *outCheck = c;
            return hr;
        };
        if (!mDevice || mPoisoned) return setCheck(NativeArenaCheck::Poisoned, E_UNEXPECTED);
        if (descriptorCount == 0 || fenceValue == 0 || fenceValue == invalidFenceValue ||
            fenceValue <= mStats.completedFenceValue)
        {
            return setCheck(NativeArenaCheck::InvalidArgument, E_INVALIDARG);
        }

        std::uint64_t startSlot = 0;
        bool reused = false;
        const std::uint64_t leaseId = mNextLeaseId++;
        if (!mSrvTrack.allocate(descriptorCount, 1ull, leaseId, fenceValue, startSlot, reused))
        {
            ++mStats.budgetExhaustionCount;
            return setCheck(NativeArenaCheck::SrvDescriptorBudgetExhausted, E_OUTOFMEMORY);
        }

        ++mStats.srvAllocationCount;
        if (reused) ++mStats.srvReusedTables;
        refreshInFlightMetrics();

        outAlloc.leaseId = leaseId;
        outAlloc.heap = mSrvHeap.Get();
        outAlloc.startSlot = static_cast<std::uint32_t>(startSlot);
        outAlloc.descriptorCount = descriptorCount;
        outAlloc.cpuBase = mSrvCpuBase;
        outAlloc.cpuBase.ptr += static_cast<SIZE_T>(startSlot) * static_cast<SIZE_T>(mSrvStep);
        outAlloc.gpuBase = mSrvGpuBase;
        outAlloc.gpuBase.ptr += static_cast<UINT64>(startSlot) * static_cast<UINT64>(mSrvStep);
        outAlloc.descriptorIncrementSize = mSrvStep;
        outAlloc.fenceValue = fenceValue;
        outAlloc.deviceEpoch = mStats.deviceEpoch;
        return setCheck(NativeArenaCheck::Ready, S_OK);
    }

    HRESULT allocateSamplerTable(
        std::uint32_t descriptorCount,
        std::uint64_t fenceValue,
        NativeDescriptorTableAllocation& outAlloc,
        NativeArenaCheck* outCheck = nullptr) noexcept
    {
        outAlloc = {};
        const auto setCheck = [&](NativeArenaCheck c, HRESULT hr) {
            if (outCheck) *outCheck = c;
            return hr;
        };
        if (!mDevice || mPoisoned) return setCheck(NativeArenaCheck::Poisoned, E_UNEXPECTED);
        if (descriptorCount == 0 || fenceValue == 0 || fenceValue == invalidFenceValue ||
            fenceValue <= mStats.completedFenceValue)
        {
            return setCheck(NativeArenaCheck::InvalidArgument, E_INVALIDARG);
        }

        std::uint64_t startSlot = 0;
        bool reused = false;
        const std::uint64_t leaseId = mNextLeaseId++;
        if (!mSamplerTrack.allocate(descriptorCount, 1ull, leaseId, fenceValue, startSlot, reused))
        {
            ++mStats.budgetExhaustionCount;
            return setCheck(NativeArenaCheck::SamplerDescriptorBudgetExhausted, E_OUTOFMEMORY);
        }

        ++mStats.samplerAllocationCount;
        if (reused) ++mStats.samplerReusedTables;
        refreshInFlightMetrics();

        outAlloc.leaseId = leaseId;
        outAlloc.heap = mSamplerHeap.Get();
        outAlloc.startSlot = static_cast<std::uint32_t>(startSlot);
        outAlloc.descriptorCount = descriptorCount;
        outAlloc.cpuBase = mSamplerCpuBase;
        outAlloc.cpuBase.ptr += static_cast<SIZE_T>(startSlot) * static_cast<SIZE_T>(mSamplerStep);
        outAlloc.gpuBase = mSamplerGpuBase;
        outAlloc.gpuBase.ptr += static_cast<UINT64>(startSlot) * static_cast<UINT64>(mSamplerStep);
        outAlloc.descriptorIncrementSize = mSamplerStep;
        outAlloc.fenceValue = fenceValue;
        outAlloc.deviceEpoch = mStats.deviceEpoch;
        return setCheck(NativeArenaCheck::Ready, S_OK);
    }
};
}
