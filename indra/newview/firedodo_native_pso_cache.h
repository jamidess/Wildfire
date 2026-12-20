// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Content-keyed D3D12 RootSignature, Graphics PSO, and Compute PSO cache with
// device-identity, adapter-LUID, device-epoch, and option-revision invalidation.
#pragma once

#include <d3d12.h>
#include <wrl/client.h>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>

namespace firedodo_native
{
struct NativePipelineCacheStats
{
    std::uint64_t rootSigHits = 0;
    std::uint64_t rootSigMisses = 0;
    std::uint64_t graphicsPsoHits = 0;
    std::uint64_t graphicsPsoMisses = 0;
    std::uint64_t computePsoHits = 0;
    std::uint64_t computePsoMisses = 0;
    std::uint64_t epochInvalidations = 0;
    std::uint64_t optionInvalidations = 0;
    std::uint64_t deviceInvalidations = 0;
    std::uint64_t evictions = 0;
    std::size_t liveRootSignatures = 0;
    std::size_t liveGraphicsPsos = 0;
    std::size_t liveComputePsos = 0;
};

class NativePipelineCache
{
    template<class T> using Com = Microsoft::WRL::ComPtr<T>;

    struct RootSigEntry
    {
        Com<IUnknown> deviceIdentity;
        Com<ID3D12RootSignature> rootSignature;
        std::uint64_t deviceEpoch = 0;
        std::uint64_t optionsRevision = 0;
        std::uint64_t lastUse = 0;
    };

    struct PsoEntry
    {
        Com<IUnknown> deviceIdentity;
        Com<ID3D12RootSignature> rootSignature;
        Com<ID3D12PipelineState> pipelineState;
        std::uint64_t deviceEpoch = 0;
        std::uint64_t optionsRevision = 0;
        std::uint64_t lastUse = 0;
    };

    mutable std::mutex mMutex;
    std::unordered_map<std::string, RootSigEntry> mRootSignatures;
    std::unordered_map<std::string, PsoEntry> mGraphicsPsos;
    std::unordered_map<std::string, PsoEntry> mComputePsos;
    std::uint64_t mDeviceEpoch = 1;
    std::uint64_t mOptionsRevision = 1;
    std::uint64_t mClock = 0;
    std::size_t mMaxRootSignatures = 256;
    std::size_t mMaxGraphicsPsos = 512;
    std::size_t mMaxComputePsos = 256;
    NativePipelineCacheStats mStats{};

    template<class T>
    static void appendPod(std::string& key, const T& value)
    {
        key.append(reinterpret_cast<const char*>(&value), sizeof(T));
    }

    static void appendBytes(std::string& key, const void* ptr, std::size_t len)
    {
        appendPod(key, len);
        if (!ptr || !len)
            return;
        if (len <= 64u)
        {
            key.append(static_cast<const char*>(ptr), len);
            return;
        }
        const auto* bytes = static_cast<const std::uint8_t*>(ptr);
        std::uint64_t h1 = 14695981039346656037ull ^ static_cast<std::uint64_t>(len);
        std::uint64_t h2 = 0x9e3779b97f4a7c15ull ^ static_cast<std::uint64_t>(len);
        std::size_t i = 0;
        for (; i + 8u <= len; i += 8u)
        {
            std::uint64_t w = 0;
            std::memcpy(&w, bytes + i, sizeof(w));
            h1 = (h1 ^ w) * 1099511628211ull;
            h2 = (h2 ^ ((w << 31) | (w >> 33))) * 0xbf58476d1ce4e5b9ull;
        }
        for (; i < len; ++i)
        {
            h1 = (h1 ^ bytes[i]) * 1099511628211ull;
            h2 = (h2 ^ bytes[i]) * 0x94d049bb133111ebull;
        }
        appendPod(key, h1);
        appendPod(key, h2);
    }

    static void appendCString(std::string& key, const char* str)
    {
        if (str)
            key.append(str, std::strlen(str));
        key.push_back('\0');
    }

    static void appendBytecode(std::string& key, const D3D12_SHADER_BYTECODE& bc)
    {
        if (bc.pShaderBytecode && bc.BytecodeLength)
            appendBytes(key, bc.pShaderBytecode, bc.BytecodeLength);
        else
        {
            const std::size_t zero = 0;
            appendPod(key, zero);
        }
    }

    template<class Map>
    void evictOldestIfFull(Map& map, std::size_t maxEntries)
    {
        while (!map.empty() && map.size() >= maxEntries)
        {
            auto victim = map.begin();
            for (auto it = map.begin(); it != map.end(); ++it)
            {
                if (it->second.lastUse < victim->second.lastUse)
                    victim = it;
            }
            map.erase(victim);
            ++mStats.evictions;
        }
    }

    void updateLiveCountsLocked() noexcept
    {
        mStats.liveRootSignatures = mRootSignatures.size();
        mStats.liveGraphicsPsos = mGraphicsPsos.size();
        mStats.liveComputePsos = mComputePsos.size();
    }

public:
    NativePipelineCache() = default;
    NativePipelineCache(const NativePipelineCache&) = delete;
    NativePipelineCache& operator=(const NativePipelineCache&) = delete;

    void clear() noexcept
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mRootSignatures.clear();
        mGraphicsPsos.clear();
        mComputePsos.clear();
        mClock = 0;
        mDeviceEpoch = 1;
        mOptionsRevision = 1;
        mStats = {};
    }

    void setLimits(std::size_t maxRootSigs, std::size_t maxGraphicsPsos, std::size_t maxComputePsos) noexcept
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mMaxRootSignatures = maxRootSigs ? maxRootSigs : 1;
        mMaxGraphicsPsos = maxGraphicsPsos ? maxGraphicsPsos : 1;
        mMaxComputePsos = maxComputePsos ? maxComputePsos : 1;
        while (mRootSignatures.size() > mMaxRootSignatures)
            evictOldestIfFull(mRootSignatures, mMaxRootSignatures + 1);
        while (mGraphicsPsos.size() > mMaxGraphicsPsos)
            evictOldestIfFull(mGraphicsPsos, mMaxGraphicsPsos + 1);
        while (mComputePsos.size() > mMaxComputePsos)
            evictOldestIfFull(mComputePsos, mMaxComputePsos + 1);
        updateLiveCountsLocked();
    }

    std::uint64_t deviceEpoch() const noexcept
    {
        std::lock_guard<std::mutex> lock(mMutex);
        return mDeviceEpoch;
    }

    std::uint64_t optionsRevision() const noexcept
    {
        std::lock_guard<std::mutex> lock(mMutex);
        return mOptionsRevision;
    }

    std::uint64_t advanceDeviceEpoch() noexcept
    {
        std::lock_guard<std::mutex> lock(mMutex);
        ++mDeviceEpoch;
        ++mStats.epochInvalidations;
        mRootSignatures.clear();
        mGraphicsPsos.clear();
        mComputePsos.clear();
        updateLiveCountsLocked();
        return mDeviceEpoch;
    }

    void setDeviceEpoch(std::uint64_t epoch) noexcept
    {
        if (!epoch) return;
        std::lock_guard<std::mutex> lock(mMutex);
        if (epoch != mDeviceEpoch)
        {
            mDeviceEpoch = epoch;
            ++mStats.epochInvalidations;
            mRootSignatures.clear();
            mGraphicsPsos.clear();
            mComputePsos.clear();
            updateLiveCountsLocked();
        }
    }

    std::uint64_t advanceOptionsRevision() noexcept
    {
        std::lock_guard<std::mutex> lock(mMutex);
        ++mOptionsRevision;
        ++mStats.optionInvalidations;
        mRootSignatures.clear();
        mGraphicsPsos.clear();
        mComputePsos.clear();
        updateLiveCountsLocked();
        return mOptionsRevision;
    }

    void invalidateDevice(ID3D12Device* device) noexcept
    {
        if (!device) return;
        Com<IUnknown> identity;
        if (FAILED(device->QueryInterface(IID_PPV_ARGS(&identity))) || !identity) return;
        std::lock_guard<std::mutex> lock(mMutex);
        bool removed = false;
        for (auto it = mRootSignatures.begin(); it != mRootSignatures.end();)
        {
            if (it->second.deviceIdentity.Get() == identity.Get())
            {
                it = mRootSignatures.erase(it);
                removed = true;
            }
            else ++it;
        }
        for (auto it = mGraphicsPsos.begin(); it != mGraphicsPsos.end();)
        {
            if (it->second.deviceIdentity.Get() == identity.Get())
            {
                it = mGraphicsPsos.erase(it);
                removed = true;
            }
            else ++it;
        }
        for (auto it = mComputePsos.begin(); it != mComputePsos.end();)
        {
            if (it->second.deviceIdentity.Get() == identity.Get())
            {
                it = mComputePsos.erase(it);
                removed = true;
            }
            else ++it;
        }
        if (removed) ++mStats.deviceInvalidations;
        updateLiveCountsLocked();
    }

    NativePipelineCacheStats stats() const noexcept
    {
        std::lock_guard<std::mutex> lock(mMutex);
        return mStats;
    }

    HRESULT getOrCreateRootSignature(ID3D12Device* device, UINT nodeMask, const void* blob,
        SIZE_T blobLength, ID3D12RootSignature** ppRootSignature)
    {
        if (!ppRootSignature) return E_POINTER;
        *ppRootSignature = nullptr;
        if (!device || !blob || !blobLength) return E_INVALIDARG;
        Com<IUnknown> devId;
        HRESULT hr = device->QueryInterface(IID_PPV_ARGS(&devId));
        if (FAILED(hr) || !devId) return FAILED(hr) ? hr : E_INVALIDARG;
        const LUID luid = device->GetAdapterLuid();

        std::string key;
        key.reserve(128);
        const auto devPtr = reinterpret_cast<std::uintptr_t>(devId.Get());
        appendPod(key, devPtr);
        appendPod(key, luid);
        appendPod(key, nodeMask);
        appendBytes(key, blob, blobLength);

        std::uint64_t capturedEpoch = 0;
        std::uint64_t capturedOptions = 0;
        {
            std::lock_guard<std::mutex> lock(mMutex);
            capturedEpoch = mDeviceEpoch;
            capturedOptions = mOptionsRevision;

            const auto found = mRootSignatures.find(key);
            if (found != mRootSignatures.end() && found->second.rootSignature &&
                found->second.deviceIdentity.Get() == devId.Get() &&
                found->second.deviceEpoch == mDeviceEpoch &&
                found->second.optionsRevision == mOptionsRevision)
            {
                found->second.lastUse = ++mClock;
                ++mStats.rootSigHits;
                *ppRootSignature = found->second.rootSignature.Get();
                (*ppRootSignature)->AddRef();
                return S_OK;
            }
        }

        Com<ID3D12RootSignature> created;
        hr = device->CreateRootSignature(nodeMask, blob, blobLength, IID_PPV_ARGS(&created));
        if (FAILED(hr) || !created) return FAILED(hr) ? hr : E_FAIL;

        {
            std::lock_guard<std::mutex> lock(mMutex);
            ++mStats.rootSigMisses;
            if (mDeviceEpoch == capturedEpoch && mOptionsRevision == capturedOptions)
            {
                evictOldestIfFull(mRootSignatures, mMaxRootSignatures);
                RootSigEntry entry;
                entry.deviceIdentity = devId;
                entry.rootSignature = created;
                entry.deviceEpoch = capturedEpoch;
                entry.optionsRevision = capturedOptions;
                entry.lastUse = ++mClock;
                mRootSignatures[std::move(key)] = std::move(entry);
                updateLiveCountsLocked();
            }
        }
        *ppRootSignature = created.Detach();
        return S_OK;
    }

    HRESULT getOrCreateGraphicsPso(ID3D12Device* device,
        const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc, ID3D12PipelineState** ppPipelineState)
    {
        if (!ppPipelineState) return E_POINTER;
        *ppPipelineState = nullptr;
        if (!device || !desc.pRootSignature) return E_INVALIDARG;
        if (desc.InputLayout.NumElements > 0 && !desc.InputLayout.pInputElementDescs)
            return E_INVALIDARG;
        if (desc.StreamOutput.NumEntries > 0 && !desc.StreamOutput.pSODeclaration)
            return E_INVALIDARG;
        if (desc.StreamOutput.NumStrides > 0 && !desc.StreamOutput.pBufferStrides)
            return E_INVALIDARG;

        Com<IUnknown> devId;
        HRESULT hr = device->QueryInterface(IID_PPV_ARGS(&devId));
        if (FAILED(hr) || !devId) return FAILED(hr) ? hr : E_INVALIDARG;
        Com<ID3D12Device> rootDev;
        hr = desc.pRootSignature->GetDevice(IID_PPV_ARGS(&rootDev));
        if (FAILED(hr) || !rootDev) return E_INVALIDARG;
        Com<IUnknown> rootDevId;
        hr = rootDev->QueryInterface(IID_PPV_ARGS(&rootDevId));
        if (FAILED(hr) || rootDevId.Get() != devId.Get()) return E_INVALIDARG;

        Com<IUnknown> rootId;
        hr = desc.pRootSignature->QueryInterface(IID_PPV_ARGS(&rootId));
        if (FAILED(hr) || !rootId) return E_INVALIDARG;

        const LUID luid = device->GetAdapterLuid();
        std::string key;
        key.reserve(512);
        const auto devPtr = reinterpret_cast<std::uintptr_t>(devId.Get());
        const auto rootPtr = reinterpret_cast<std::uintptr_t>(rootId.Get());
        appendPod(key, devPtr);
        appendPod(key, luid);
        appendPod(key, rootPtr);
        appendBytecode(key, desc.VS);
        appendBytecode(key, desc.PS);
        appendBytecode(key, desc.DS);
        appendBytecode(key, desc.HS);
        appendBytecode(key, desc.GS);
        appendPod(key, desc.StreamOutput.NumEntries);
        appendPod(key, desc.StreamOutput.NumStrides);
        appendPod(key, desc.StreamOutput.RasterizedStream);
        for (UINT i = 0; i < desc.StreamOutput.NumEntries; ++i)
        {
            const auto& so = desc.StreamOutput.pSODeclaration[i];
            appendPod(key, so.Stream);
            appendCString(key, so.SemanticName);
            appendPod(key, so.SemanticIndex);
            appendPod(key, so.StartComponent);
            appendPod(key, so.ComponentCount);
            appendPod(key, so.OutputSlot);
        }
        if (desc.StreamOutput.NumStrides)
            appendBytes(key, desc.StreamOutput.pBufferStrides,
                desc.StreamOutput.NumStrides * sizeof(UINT));
        appendPod(key, desc.BlendState);
        appendPod(key, desc.SampleMask);
        appendPod(key, desc.RasterizerState);
        appendPod(key, desc.DepthStencilState);
        appendPod(key, desc.InputLayout.NumElements);
        for (UINT i = 0; i < desc.InputLayout.NumElements; ++i)
        {
            const auto& el = desc.InputLayout.pInputElementDescs[i];
            appendCString(key, el.SemanticName);
            appendPod(key, el.SemanticIndex);
            appendPod(key, el.Format);
            appendPod(key, el.InputSlot);
            appendPod(key, el.AlignedByteOffset);
            appendPod(key, el.InputSlotClass);
            appendPod(key, el.InstanceDataStepRate);
        }
        appendPod(key, desc.IBStripCutValue);
        appendPod(key, desc.PrimitiveTopologyType);
        appendPod(key, desc.NumRenderTargets);
        appendPod(key, desc.RTVFormats);
        appendPod(key, desc.DSVFormat);
        appendPod(key, desc.SampleDesc);
        appendPod(key, desc.NodeMask);
        appendPod(key, desc.Flags);
        appendBytes(key, desc.CachedPSO.pCachedBlob, desc.CachedPSO.CachedBlobSizeInBytes);

        std::uint64_t capturedEpoch = 0;
        std::uint64_t capturedOptions = 0;
        {
            std::lock_guard<std::mutex> lock(mMutex);
            capturedEpoch = mDeviceEpoch;
            capturedOptions = mOptionsRevision;

            const auto found = mGraphicsPsos.find(key);
            if (found != mGraphicsPsos.end() && found->second.pipelineState &&
                found->second.deviceIdentity.Get() == devId.Get() &&
                found->second.deviceEpoch == mDeviceEpoch &&
                found->second.optionsRevision == mOptionsRevision)
            {
                found->second.lastUse = ++mClock;
                ++mStats.graphicsPsoHits;
                *ppPipelineState = found->second.pipelineState.Get();
                (*ppPipelineState)->AddRef();
                return S_OK;
            }
        }

        Com<ID3D12PipelineState> created;
        hr = device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&created));
        if (FAILED(hr) || !created) return FAILED(hr) ? hr : E_FAIL;

        {
            std::lock_guard<std::mutex> lock(mMutex);
            ++mStats.graphicsPsoMisses;
            if (mDeviceEpoch == capturedEpoch && mOptionsRevision == capturedOptions)
            {
                evictOldestIfFull(mGraphicsPsos, mMaxGraphicsPsos);
                PsoEntry entry;
                entry.deviceIdentity = devId;
                entry.rootSignature = desc.pRootSignature;
                entry.pipelineState = created;
                entry.deviceEpoch = capturedEpoch;
                entry.optionsRevision = capturedOptions;
                entry.lastUse = ++mClock;
                mGraphicsPsos[std::move(key)] = std::move(entry);
                updateLiveCountsLocked();
            }
        }
        *ppPipelineState = created.Detach();
        return S_OK;
    }

    HRESULT getOrCreateComputePso(ID3D12Device* device,
        const D3D12_COMPUTE_PIPELINE_STATE_DESC& desc, ID3D12PipelineState** ppPipelineState)
    {
        if (!ppPipelineState) return E_POINTER;
        *ppPipelineState = nullptr;
        if (!device || !desc.pRootSignature || !desc.CS.pShaderBytecode || !desc.CS.BytecodeLength)
            return E_INVALIDARG;

        Com<IUnknown> devId;
        HRESULT hr = device->QueryInterface(IID_PPV_ARGS(&devId));
        if (FAILED(hr) || !devId) return FAILED(hr) ? hr : E_INVALIDARG;
        Com<ID3D12Device> rootDev;
        hr = desc.pRootSignature->GetDevice(IID_PPV_ARGS(&rootDev));
        if (FAILED(hr) || !rootDev) return E_INVALIDARG;
        Com<IUnknown> rootDevId;
        hr = rootDev->QueryInterface(IID_PPV_ARGS(&rootDevId));
        if (FAILED(hr) || rootDevId.Get() != devId.Get()) return E_INVALIDARG;

        Com<IUnknown> rootId;
        hr = desc.pRootSignature->QueryInterface(IID_PPV_ARGS(&rootId));
        if (FAILED(hr) || !rootId) return E_INVALIDARG;

        const LUID luid = device->GetAdapterLuid();
        std::string key;
        key.reserve(128);
        const auto devPtr = reinterpret_cast<std::uintptr_t>(devId.Get());
        const auto rootPtr = reinterpret_cast<std::uintptr_t>(rootId.Get());
        appendPod(key, devPtr);
        appendPod(key, luid);
        appendPod(key, rootPtr);
        appendBytecode(key, desc.CS);
        appendPod(key, desc.NodeMask);
        appendPod(key, desc.Flags);
        appendBytes(key, desc.CachedPSO.pCachedBlob, desc.CachedPSO.CachedBlobSizeInBytes);

        std::uint64_t capturedEpoch = 0;
        std::uint64_t capturedOptions = 0;
        {
            std::lock_guard<std::mutex> lock(mMutex);
            capturedEpoch = mDeviceEpoch;
            capturedOptions = mOptionsRevision;

            const auto found = mComputePsos.find(key);
            if (found != mComputePsos.end() && found->second.pipelineState &&
                found->second.deviceIdentity.Get() == devId.Get() &&
                found->second.deviceEpoch == mDeviceEpoch &&
                found->second.optionsRevision == mOptionsRevision)
            {
                found->second.lastUse = ++mClock;
                ++mStats.computePsoHits;
                *ppPipelineState = found->second.pipelineState.Get();
                (*ppPipelineState)->AddRef();
                return S_OK;
            }
        }

        Com<ID3D12PipelineState> created;
        hr = device->CreateComputePipelineState(&desc, IID_PPV_ARGS(&created));
        if (FAILED(hr) || !created) return FAILED(hr) ? hr : E_FAIL;

        {
            std::lock_guard<std::mutex> lock(mMutex);
            ++mStats.computePsoMisses;
            if (mDeviceEpoch == capturedEpoch && mOptionsRevision == capturedOptions)
            {
                evictOldestIfFull(mComputePsos, mMaxComputePsos);
                PsoEntry entry;
                entry.deviceIdentity = devId;
                entry.rootSignature = desc.pRootSignature;
                entry.pipelineState = created;
                entry.deviceEpoch = capturedEpoch;
                entry.optionsRevision = capturedOptions;
                entry.lastUse = ++mClock;
                mComputePsos[std::move(key)] = std::move(entry);
                updateLiveCountsLocked();
            }
        }
        *ppPipelineState = created.Detach();
        return S_OK;
    }
};

inline NativePipelineCache& processNativePipelineCache() noexcept
{
    static NativePipelineCache cache;
    return cache;
}

inline HRESULT createCachedRootSignature(ID3D12Device* device, UINT nodeMask,
    const void* blob, SIZE_T blobLength, ID3D12RootSignature** ppRootSignature)
{
    return processNativePipelineCache().getOrCreateRootSignature(
        device, nodeMask, blob, blobLength, ppRootSignature);
}

inline HRESULT createCachedGraphicsPipelineState(ID3D12Device* device,
    const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc, ID3D12PipelineState** ppPipelineState)
{
    return processNativePipelineCache().getOrCreateGraphicsPso(device, desc, ppPipelineState);
}

inline HRESULT createCachedComputePipelineState(ID3D12Device* device,
    const D3D12_COMPUTE_PIPELINE_STATE_DESC& desc, ID3D12PipelineState** ppPipelineState)
{
    return processNativePipelineCache().getOrCreateComputePso(device, desc, ppPipelineState);
}
}
