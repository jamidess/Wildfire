// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Persistent D3D12 asset cache with resource-ID, content/mip version, device-epoch,
// typed color-space/sampler/mip contracts, byte-exact deduplication, fenced staging
// retirement, delayed-consumer protection, and GPU/process residency tracking.
#pragma once

#include "firedodo_native_frontend_state.h"
#include "firedodo_native_finalized_texture.h"
#include "firedodo_native_sky_upload.h"
#include <d3d12.h>
#include <dxgi1_4.h>
#include <psapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace firedodo_native
{
enum class NativeAssetCacheCheck
{
    Ready,
    InvalidArgument,
    DeviceMismatch,
    StaleEpoch,
    ResidentBudgetExhausted,
    StagingBudgetExhausted,
    InFlightProtected,
    Poisoned
};

struct NativeAssetCacheBudget
{
    std::uint64_t maxResidentBytes = 512ull * 1024ull * 1024ull;
    std::uint64_t maxStagingBytes = 256ull * 1024ull * 1024ull;
    std::size_t maxEntries = 2048;

    bool valid() const noexcept
    {
        return maxResidentBytes >= 4096 && maxStagingBytes >= 4096 && maxEntries >= 1;
    }
};

struct NativeAssetResidencyReport
{
    std::uint64_t logicalReferencedBytes = 0;
    std::uint64_t uniqueGpuResidentBytes = 0;
    std::uint64_t pendingUploadStagingBytes = 0;
    std::uint64_t pendingRetirementBytes = 0;
    std::uint64_t peakGpuResidentBytes = 0;
    std::uint64_t peakUploadStagingBytes = 0;
    std::uint64_t steadyStateGpuResidentBytes = 0;
    std::uint64_t dxgiLocalUsageBytes = 0;
    std::uint64_t dxgiLocalBudgetBytes = 0;
    std::uint64_t processWorkingSetBytes = 0;
    std::uint64_t textureHits = 0;
    std::uint64_t textureMisses = 0;
    std::uint64_t byteExactSharedHits = 0;
    std::uint64_t bufferHits = 0;
    std::uint64_t bufferMisses = 0;
    std::uint64_t mutationsInvalidated = 0;
    std::uint64_t versionUpgrades = 0;
    std::uint64_t evictions = 0;
    std::uint64_t inFlightEvictionBlocks = 0;
    std::uint64_t stagingRetirements = 0;
    std::uint64_t delayedConsumerRetirements = 0;
    std::uint64_t epochInvalidations = 0;
    std::uint64_t gpuDirectPublications = 0;
    std::uint64_t gpuPublicationReusedTargets = 0;
    std::size_t liveTextureEntries = 0;
    std::size_t uniqueGpuTextures = 0;
    std::size_t liveBufferEntries = 0;
    std::size_t pendingRetirementCount = 0;
};

struct NativeCachedTextureLease
{
    Id resourceId = 0;
    std::uint64_t version = 0;
    std::uint64_t contentHash = 0;
    std::uint64_t deviceEpoch = 0;
    std::uint64_t fenceValue = 0;
    ID3D12Resource* texture = nullptr;
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    D3D12_SAMPLER_DESC sampler{};
    bool sharedStorage = false;
    bool pendingUpload = false;

    bool valid() const noexcept
    {
        return resourceId && version && deviceEpoch && fenceValue && texture != nullptr;
    }
};

struct NativeCachedBufferLease
{
    Id bufferId = 0;
    std::uint64_t revision = 0;
    std::uint64_t deviceEpoch = 0;
    std::uint64_t fenceValue = 0;
    ID3D12Resource* vertexBuffer = nullptr;
    ID3D12Resource* indexBuffer = nullptr;
    D3D12_VERTEX_BUFFER_VIEW vertexView{};
    D3D12_INDEX_BUFFER_VIEW indexView{};
    std::uint32_t vertexCount = 0;
    std::uint32_t indexCount = 0;

    bool valid() const noexcept
    {
        return bufferId && revision && deviceEpoch && fenceValue &&
               vertexBuffer && indexBuffer && vertexCount && indexCount;
    }
};

class NativeAssetCache
{
    template<class T> using Com = Microsoft::WRL::ComPtr<T>;

    struct SharedGpuTextureStorage
    {
        Id primaryResourceId = 0;
        std::uint64_t pixelContentHash = 0;
        std::uint64_t deviceEpoch = 0;
        SkyTextureFormat format = SkyTextureFormat::LinearRGBA8;
        std::vector<SkyTextureMip> mips;
        // Release the cache COM borrow before its shared physical-budget owner.
        NativeFinalizedTexture finalizedOwner;
        SkyTextureUpload upload;
        std::uint64_t gpuBytes = 0;
        std::uint64_t stagingBytes = 0;
        std::uint64_t uploadFenceValue = 0;
        std::uint64_t baseConsumerFenceValue = 0;
        std::uint64_t maxConsumerFenceValue = 0;
        std::vector<std::uint64_t> activeHoldFences;
        std::uint32_t gpuWidth = 0;
        std::uint32_t gpuHeight = 0;
        mutable std::uint64_t lastScanStamp = 0;
        bool uploaded = false;
        bool gpuOnlyResident = false;
    };

    struct TextureEntry
    {
        Id resourceId = 0;
        std::uint64_t version = 0;
        std::uint64_t contentRevision = 0;
        std::uint64_t deviceEpoch = 0;
        SkyTextureRole role = SkyTextureRole::Environment;
        SkyTextureFormat format = SkyTextureFormat::LinearRGBA8;
        SkyTextureWrap wrapU = SkyTextureWrap::Clamp;
        SkyTextureWrap wrapV = SkyTextureWrap::Clamp;
        SkyTextureFilter filter = SkyTextureFilter::Linear;
        std::optional<std::uint32_t> lastMip;
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        D3D12_SAMPLER_DESC sampler{};
        std::shared_ptr<SharedGpuTextureStorage> storage;
        std::uint64_t logicalBytes = 0;
        std::uint64_t lastUse = 0;
        std::uint64_t baseConsumerFenceValue = 0;
        std::uint64_t maxConsumerFenceValue = 0;
        std::vector<std::uint64_t> activeHoldFences;
    };

    struct SharedCpuBufferPayload
    {
        std::vector<GrassVertex> vertices;
        std::vector<std::uint32_t> indices;
    };

    struct BufferEntry
    {
        Id bufferId = 0;
        std::uint64_t revision = 0;
        std::uint64_t deviceEpoch = 0;
        std::shared_ptr<const SharedCpuBufferPayload> cpuPayload;
        Com<ID3D12Resource> vertexBuffer;
        Com<ID3D12Resource> indexBuffer;
        D3D12_VERTEX_BUFFER_VIEW vertexView{};
        D3D12_INDEX_BUFFER_VIEW indexView{};
        std::uint64_t gpuBytes = 0;
        std::uint64_t lastUse = 0;
        std::uint64_t baseConsumerFenceValue = 0;
        std::uint64_t maxConsumerFenceValue = 0;
        std::vector<std::uint64_t> activeHoldFences;
    };

    struct RetiredResourceHold
    {
        Id assetId = 0;
        std::shared_ptr<SharedGpuTextureStorage> textureStorage;
        Com<ID3D12Resource> vertexBuffer;
        Com<ID3D12Resource> indexBuffer;
        std::uint64_t gpuBytes = 0;
        std::uint64_t baseConsumerFenceValue = 0;
        std::uint64_t maxConsumerFenceValue = 0;
        std::vector<std::uint64_t> activeHoldFences;
    };

    struct RecycledGpuPublicationTexture
    {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        SkyTextureFormat format = SkyTextureFormat::LinearRGBA8;
        Com<ID3D12Resource> texture;
    };

    Com<ID3D12Device> mDevice;
    Com<IUnknown> mDeviceIdentity;
    LUID mAdapterLuid{};
    NativeAssetCacheBudget mBudget{};
    std::uint64_t mDeviceEpoch = 1;
    std::uint64_t mCompletedFenceValue = 0;
    std::uint64_t mClock = 0;
    mutable std::uint64_t mScanStamp = 0;
    bool mPoisoned = false;

    std::unordered_map<Id, TextureEntry> mTextures;
    std::unordered_map<Id, BufferEntry> mBuffers;
    std::vector<RetiredResourceHold> mPendingRetirement;
    std::vector<RecycledGpuPublicationTexture> mRecycledGpuOnlyTextures;
    NativeAssetResidencyReport mStats{};

    static void recordNormalFence(
        std::uint64_t& ioBase,
        std::uint64_t& ioMax,
        const std::vector<std::uint64_t>& holds,
        std::uint64_t fence) noexcept
    {
        ioBase = std::max(ioBase, fence);
        ioMax = ioBase;
        for (std::uint64_t h : holds)
            ioMax = std::max(ioMax, h);
    }

    static void addConsumerHold(
        std::uint64_t& ioBase,
        std::uint64_t& ioMax,
        std::vector<std::uint64_t>& ioHolds,
        std::uint64_t holdFence)
    {
        if (std::find(ioHolds.begin(), ioHolds.end(), holdFence) == ioHolds.end())
            ioHolds.push_back(holdFence);
        recordNormalFence(ioBase, ioMax, ioHolds, ioBase);
    }

    static void releaseConsumerHold(
        std::uint64_t& ioBase,
        std::uint64_t& ioMax,
        std::vector<std::uint64_t>& ioHolds,
        std::uint64_t holdFence,
        std::uint64_t finalFence) noexcept
    {
        auto it = std::find(ioHolds.begin(), ioHolds.end(), holdFence);
        if (it != ioHolds.end())
        {
            ioHolds.erase(it);
            ioBase = std::max(ioBase, finalFence);
        }
        else if (ioMax == holdFence)
        {
            ioBase = std::max(ioBase, finalFence);
        }
        recordNormalFence(ioBase, ioMax, ioHolds, ioBase);
    }

    static std::uint64_t computePixelContentHash(const SkyTextureSnapshot& source) noexcept
    {
        std::uint64_t hash = 1469598103934665603ull;
        const auto byte = [&](std::uint8_t v) { hash ^= v; hash *= 1099511628211ull; };
        const auto word = [&](std::uint64_t v) {
            for (unsigned s = 0; s < 64; s += 8) byte(static_cast<std::uint8_t>(v >> s));
        };
        word(static_cast<unsigned>(source.format));
        word(source.mips.size());
        for (const auto& mip : source.mips)
        {
            word(mip.width);
            word(mip.height);
            word(mip.bytes.size());
            for (std::uint8_t b : mip.bytes) byte(b);
        }
        return hash ? hash : 1;
    }

    static bool samePixelStorageContent(
        const SharedGpuTextureStorage& a, const SkyTextureSnapshot& b, std::uint64_t bHash) noexcept
    {
        if (a.gpuOnlyResident || a.pixelContentHash != bHash ||
            a.format != b.format || a.mips.size() != b.mips.size())
            return false;
        for (std::size_t i = 0; i < a.mips.size(); ++i)
        {
            if (a.mips[i].width != b.mips[i].width ||
                a.mips[i].height != b.mips[i].height ||
                a.mips[i].bytes != b.mips[i].bytes)
                return false;
        }
        return true;
    }

    static bool sameSharedPixelStorageContent(
        const SharedGpuTextureStorage& a, const SkyTextureSnapshot& b) noexcept
    {
        if (a.gpuOnlyResident || a.format != b.format || a.mips.size() != b.mips.size())
            return false;
        for (std::size_t i = 0; i < a.mips.size(); ++i)
        {
            if (a.mips[i].width != b.mips[i].width ||
                a.mips[i].height != b.mips[i].height ||
                !a.mips[i].bytes.isShared() ||
                !b.mips[i].bytes.isShared() ||
                a.mips[i].bytes.sharedIdentity() != b.mips[i].bytes.sharedIdentity())
                return false;
        }
        return true;
    }

    static D3D12_SHADER_RESOURCE_VIEW_DESC makeSrvDesc(const SkyTextureSnapshot& source) noexcept
    {
        const bool hdr = source.format == SkyTextureFormat::LinearRGBA32F;
        const DXGI_FORMAT format = hdr ? DXGI_FORMAT_R32G32B32A32_FLOAT :
            (source.format == SkyTextureFormat::SRGBA8 ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM);
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = format;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        const UINT mipLevels = source.lastMip
            ? static_cast<UINT>(*source.lastMip + 1u)
            : static_cast<UINT>(source.mips.size());
        srv.Texture2D.MostDetailedMip = 0;
        srv.Texture2D.MipLevels = mipLevels;
        return srv;
    }

    static D3D12_SAMPLER_DESC makeSamplerDesc(const SkyTextureSnapshot& source) noexcept
    {
        D3D12_SAMPLER_DESC sampler{};
        sampler.Filter = skyTextureNativeFilter(source.filter);
        const auto address = [](SkyTextureWrap wrap) {
            return wrap == SkyTextureWrap::Repeat ? D3D12_TEXTURE_ADDRESS_MODE_WRAP :
                (wrap == SkyTextureWrap::Mirror ? D3D12_TEXTURE_ADDRESS_MODE_MIRROR :
                    D3D12_TEXTURE_ADDRESS_MODE_CLAMP);
        };
        sampler.AddressU = address(source.u);
        sampler.AddressV = address(source.v);
        sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.MaxAnisotropy = 1;
        sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
        const std::size_t accessibleMips = source.lastMip
            ? static_cast<std::size_t>(*source.lastMip + 1u)
            : source.mips.size();
        sampler.MaxLOD = skyTextureNativeMaxLOD(source.filter, accessibleMips);
        return sampler;
    }

    bool storageSharedByOtherEntry(const SharedGpuTextureStorage* target, Id excludeResourceId) const noexcept
    {
        for (const auto& kv : mTextures)
        {
            if (kv.first != excludeResourceId && kv.second.storage.get() == target)
                return true;
        }
        return false;
    }

    void recomputeResidencyMetrics() noexcept
    {
        std::uint64_t uniqueGpu = 0;
        std::uint64_t staging = 0;
        // No allocation in this noexcept accounting pass. Typed publication
        // commits only after all fallible work, including container reserve.
        std::size_t uniqueTextures = 0;
        const std::uint64_t stamp = ++mScanStamp;
        for (const auto& kv : mTextures)
        {
            const auto* ptr = kv.second.storage.get();
            if (!ptr) continue;
            if (ptr->lastScanStamp != stamp)
            {
                ptr->lastScanStamp = stamp;
                ++uniqueTextures;
                uniqueGpu += ptr->gpuBytes;
                if (ptr->upload.staging) staging += ptr->stagingBytes;
            }
        }
        for (const auto& kv : mBuffers)
            uniqueGpu += kv.second.gpuBytes;

        std::uint64_t retiring = 0;
        for (const auto& hold : mPendingRetirement)
        {
            retiring += hold.gpuBytes;
            if (hold.textureStorage && hold.textureStorage->upload.staging)
                staging += hold.textureStorage->stagingBytes;
        }

        mStats.uniqueGpuResidentBytes = uniqueGpu;
        mStats.pendingUploadStagingBytes = staging;
        mStats.pendingRetirementBytes = retiring;
        mStats.liveTextureEntries = mTextures.size();
        mStats.uniqueGpuTextures = uniqueTextures;
        mStats.liveBufferEntries = mBuffers.size();
        mStats.pendingRetirementCount = mPendingRetirement.size();
        if (uniqueGpu + retiring > mStats.peakGpuResidentBytes)
            mStats.peakGpuResidentBytes = uniqueGpu + retiring;
        if (staging > mStats.peakUploadStagingBytes)
            mStats.peakUploadStagingBytes = staging;
        if (retiring == 0 && staging == 0)
            mStats.steadyStateGpuResidentBytes = uniqueGpu;
    }

    void recycleGpuPublicationTextureIfEligible(SharedGpuTextureStorage& storage)
    {
        if (!mPoisoned && !storage.finalizedOwner.valid() && storage.gpuOnlyResident && storage.upload.texture &&
            storage.gpuWidth > 0 && storage.gpuHeight > 0 &&
            mRecycledGpuOnlyTextures.size() < 32u)
        {
            mRecycledGpuOnlyTextures.push_back({
                storage.gpuWidth,
                storage.gpuHeight,
                storage.format,
                std::move(storage.upload.texture)});
        }
    }

    void moveTextureEntryToRetirement(TextureEntry&& entry)
    {
        if (!entry.storage) return;
        const bool stillShared = storageSharedByOtherEntry(entry.storage.get(), entry.resourceId);
        if (stillShared) return;
        const std::uint64_t requiredFence = std::max({
            entry.maxConsumerFenceValue,
            entry.storage->maxConsumerFenceValue,
            entry.storage->uploadFenceValue});
        if (requiredFence <= mCompletedFenceValue && !mPoisoned)
        {
            recycleGpuPublicationTextureIfEligible(*entry.storage);
            return;
        }
        RetiredResourceHold hold;
        hold.assetId = entry.resourceId;
        hold.gpuBytes = entry.storage->gpuBytes;
        hold.baseConsumerFenceValue = std::max({
            entry.baseConsumerFenceValue,
            entry.storage->baseConsumerFenceValue,
            entry.storage->uploadFenceValue});
        hold.activeHoldFences = std::move(entry.activeHoldFences);
        for (std::uint64_t h : entry.storage->activeHoldFences)
        {
            if (std::find(hold.activeHoldFences.begin(), hold.activeHoldFences.end(), h) ==
                hold.activeHoldFences.end())
            {
                hold.activeHoldFences.push_back(h);
            }
        }
        recordNormalFence(
            hold.baseConsumerFenceValue,
            hold.maxConsumerFenceValue,
            hold.activeHoldFences,
            hold.baseConsumerFenceValue);
        hold.maxConsumerFenceValue = std::max(hold.maxConsumerFenceValue, requiredFence);
        hold.textureStorage = std::move(entry.storage);
        mPendingRetirement.push_back(std::move(hold));
    }

    void moveBufferEntryToRetirement(BufferEntry&& entry)
    {
        if (entry.maxConsumerFenceValue <= mCompletedFenceValue && !mPoisoned)
            return;
        RetiredResourceHold hold;
        hold.assetId = entry.bufferId;
        hold.vertexBuffer = std::move(entry.vertexBuffer);
        hold.indexBuffer = std::move(entry.indexBuffer);
        hold.gpuBytes = entry.gpuBytes;
        hold.baseConsumerFenceValue = entry.baseConsumerFenceValue;
        hold.maxConsumerFenceValue = entry.maxConsumerFenceValue;
        hold.activeHoldFences = std::move(entry.activeHoldFences);
        mPendingRetirement.push_back(std::move(hold));
    }

    bool evictOneIdleTexture()
    {
        auto victim = mTextures.end();
        for (auto it = mTextures.begin(); it != mTextures.end(); ++it)
        {
            const auto& entry = it->second;
            const std::uint64_t busyFence = std::max({
                entry.maxConsumerFenceValue,
                entry.storage ? entry.storage->maxConsumerFenceValue : 0ull,
                entry.storage ? entry.storage->uploadFenceValue : 0ull});
            if (busyFence > mCompletedFenceValue)
                continue;
            if (victim == mTextures.end() || entry.lastUse < victim->second.lastUse)
                victim = it;
        }
        if (victim == mTextures.end())
        {
            if (!mTextures.empty()) ++mStats.inFlightEvictionBlocks;
            return false;
        }
        TextureEntry removed = std::move(victim->second);
        mTextures.erase(victim);
        moveTextureEntryToRetirement(std::move(removed));
        ++mStats.evictions;
        recomputeResidencyMetrics();
        return true;
    }

    bool evictOneIdleAsset()
    {
        auto texVictim = mTextures.end();
        for (auto it = mTextures.begin(); it != mTextures.end(); ++it)
        {
            const auto& entry = it->second;
            const std::uint64_t busyFence = std::max({
                entry.maxConsumerFenceValue,
                entry.storage ? entry.storage->maxConsumerFenceValue : 0ull,
                entry.storage ? entry.storage->uploadFenceValue : 0ull});
            if (busyFence > mCompletedFenceValue)
                continue;
            if (texVictim == mTextures.end() || entry.lastUse < texVictim->second.lastUse)
                texVictim = it;
        }

        auto bufVictim = mBuffers.end();
        for (auto it = mBuffers.begin(); it != mBuffers.end(); ++it)
        {
            const auto& entry = it->second;
            if (entry.maxConsumerFenceValue > mCompletedFenceValue)
                continue;
            if (bufVictim == mBuffers.end() || entry.lastUse < bufVictim->second.lastUse)
                bufVictim = it;
        }

        if (texVictim == mTextures.end() && bufVictim == mBuffers.end())
        {
            if (!mTextures.empty() || !mBuffers.empty())
                ++mStats.inFlightEvictionBlocks;
            return false;
        }

        if (texVictim != mTextures.end() &&
            (bufVictim == mBuffers.end() || texVictim->second.lastUse <= bufVictim->second.lastUse))
        {
            TextureEntry removed = std::move(texVictim->second);
            mTextures.erase(texVictim);
            moveTextureEntryToRetirement(std::move(removed));
        }
        else
        {
            BufferEntry removed = std::move(bufVictim->second);
            mBuffers.erase(bufVictim);
            moveBufferEntryToRetirement(std::move(removed));
        }
        ++mStats.evictions;
        recomputeResidencyMetrics();
        return true;
    }

public:
    struct StorageMutableState
    {
        SharedGpuTextureStorage* ptr = nullptr;
        std::uint64_t uploadFenceValue = 0;
        std::uint64_t baseConsumerFenceValue = 0;
        std::uint64_t maxConsumerFenceValue = 0;
        std::vector<std::uint64_t> activeHoldFences;
        bool uploaded = false;
    };

    struct TickCheckpoint
    {
        std::uint64_t clock = 0;
        std::unordered_map<Id, TextureEntry> textures;
        std::unordered_map<Id, BufferEntry> buffers;
        std::vector<RetiredResourceHold> pendingRetirement;
        std::vector<RecycledGpuPublicationTexture> recycledGpuOnlyTextures;
        std::vector<StorageMutableState> storageStates;
        NativeAssetResidencyReport stats{};
    };

    NativeAssetCache() = default;
    NativeAssetCache(const NativeAssetCache&) = delete;
    NativeAssetCache& operator=(const NativeAssetCache&) = delete;

    TickCheckpoint saveCheckpoint() const
    {
        TickCheckpoint cp;
        cp.clock = mClock;
        cp.textures = mTextures;
        cp.buffers = mBuffers;
        cp.pendingRetirement = mPendingRetirement;
        cp.recycledGpuOnlyTextures = mRecycledGpuOnlyTextures;
        cp.stats = mStats;

        const std::uint64_t stamp = ++mScanStamp;
        cp.storageStates.reserve(mTextures.size() + mPendingRetirement.size());
        const auto recordStorage = [&](const std::shared_ptr<SharedGpuTextureStorage>& st) {
            if (!st || st->lastScanStamp == stamp) return;
            st->lastScanStamp = stamp;
            cp.storageStates.push_back({
                st.get(),
                st->uploadFenceValue,
                st->baseConsumerFenceValue,
                st->maxConsumerFenceValue,
                st->activeHoldFences,
                st->uploaded});
        };
        for (const auto& kv : mTextures) recordStorage(kv.second.storage);
        for (const auto& h : mPendingRetirement) recordStorage(h.textureStorage);
        return cp;
    }

    void restoreCheckpoint(TickCheckpoint&& cp)
    {
        for (auto& st : cp.storageStates)
        {
            if (!st.ptr) continue;
            st.ptr->uploadFenceValue = st.uploadFenceValue;
            st.ptr->baseConsumerFenceValue = st.baseConsumerFenceValue;
            st.ptr->maxConsumerFenceValue = st.maxConsumerFenceValue;
            st.ptr->activeHoldFences = std::move(st.activeHoldFences);
            st.ptr->uploaded = st.uploaded;
        }
        mClock = cp.clock;
        mTextures = std::move(cp.textures);
        mBuffers = std::move(cp.buffers);
        mPendingRetirement = std::move(cp.pendingRetirement);
        mRecycledGpuOnlyTextures = std::move(cp.recycledGpuOnlyTextures);
        mStats = cp.stats;
        recomputeResidencyMetrics();
    }

    HRESULT acquireOrCreateGpuPublicationTarget(
        std::uint32_t width,
        std::uint32_t height,
        SkyTextureFormat format,
        Com<ID3D12Resource>& outTexture,
        bool* outReused = nullptr)
    {
        outTexture.Reset();
        if (outReused) *outReused = false;
        if (!mDevice || mPoisoned) return E_UNEXPECTED;
        if (!width || !height || width > 16384u || height > 16384u) return E_INVALIDARG;

        for (auto it = mRecycledGpuOnlyTextures.begin(); it != mRecycledGpuOnlyTextures.end(); ++it)
        {
            if (it->width == width && it->height == height && it->format == format && it->texture)
            {
                outTexture = std::move(it->texture);
                mRecycledGpuOnlyTextures.erase(it);
                if (outReused) *outReused = true;
                ++mStats.gpuPublicationReusedTargets;
                return S_OK;
            }
        }

        const DXGI_FORMAT pubDxgiFormat =
            (format == SkyTextureFormat::LinearRGBA32F) ? DXGI_FORMAT_R32G32B32A32_FLOAT :
            (format == SkyTextureFormat::SRGBA8) ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB :
                                                   DXGI_FORMAT_R8G8B8A8_UNORM;
        D3D12_HEAP_PROPERTIES defaultHeap{};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC pubDesc{};
        pubDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        pubDesc.Width = width;
        pubDesc.Height = height;
        pubDesc.DepthOrArraySize = 1;
        pubDesc.MipLevels = 1;
        pubDesc.Format = pubDxgiFormat;
        pubDesc.SampleDesc.Count = 1;
        pubDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        pubDesc.Flags = D3D12_RESOURCE_FLAG_NONE;
        return mDevice->CreateCommittedResource(
            &defaultHeap,
            D3D12_HEAP_FLAG_NONE,
            &pubDesc,
            D3D12_RESOURCE_STATE_COPY_DEST,
            nullptr,
            IID_PPV_ARGS(&outTexture));
    }

    HRESULT create(ID3D12Device* device, const NativeAssetCacheBudget& budget = {},
        std::uint64_t initialDeviceEpoch = 1)
    {
        if (mDevice) return E_UNEXPECTED;
        if (!device || !budget.valid() || !initialDeviceEpoch || initialDeviceEpoch == invalidCompletion)
            return E_INVALIDARG;
        Com<IUnknown> identity;
        HRESULT hr = device->QueryInterface(IID_PPV_ARGS(&identity));
        if (FAILED(hr) || !identity) return FAILED(hr) ? hr : E_INVALIDARG;
        mDevice = device;
        mDeviceIdentity = std::move(identity);
        mAdapterLuid = device->GetAdapterLuid();
        mBudget = budget;
        mDeviceEpoch = initialDeviceEpoch;
        mCompletedFenceValue = 0;
        mClock = 0;
        mPoisoned = false;
        mTextures.clear();
        mBuffers.clear();
        mPendingRetirement.clear();
        mRecycledGpuOnlyTextures.clear();
        mStats = {};
        return S_OK;
    }

    bool matchesDevice(ID3D12Device* device) const noexcept
    {
        if (!mDevice || !mDeviceIdentity || !device) return false;
        Com<IUnknown> other;
        if (FAILED(device->QueryInterface(IID_PPV_ARGS(&other))) || !other) return false;
        return other.Get() == mDeviceIdentity.Get();
    }

    bool poisoned() const noexcept { return mPoisoned; }
    std::uint64_t deviceEpoch() const noexcept { return mDeviceEpoch; }
    std::uint64_t completedFenceValue() const noexcept { return mCompletedFenceValue; }

    void poison() noexcept { mPoisoned = true; }

    void clear() noexcept
    {
        mTextures.clear();
        mBuffers.clear();
        mPendingRetirement.clear();
        mRecycledGpuOnlyTextures.clear();
        mDevice.Reset();
        mDeviceIdentity.Reset();
        mAdapterLuid = {};
        mCompletedFenceValue = 0;
        mClock = 0;
        mPoisoned = false;
        ++mDeviceEpoch;
        ++mStats.epochInvalidations;
        recomputeResidencyMetrics();
    }

    std::size_t invalidateDevice(ID3D12Device* device) noexcept
    {
        if (!device || !matchesDevice(device)) return 0;
        const std::size_t removed = mTextures.size() + mBuffers.size() + mPendingRetirement.size();
        clear();
        return removed;
    }

    HRESULT advanceDeviceEpoch(ID3D12Device* newDevice, std::uint64_t newEpoch)
    {
        if (mPoisoned) return E_UNEXPECTED;
        if (!newDevice || !newEpoch || newEpoch <= mDeviceEpoch || newEpoch == invalidCompletion)
            return E_INVALIDARG;
        // All in-flight work on the previous epoch must be retired before switching device epoch.
        for (const auto& kv : mTextures)
        {
            const std::uint64_t busy = std::max({
                kv.second.maxConsumerFenceValue,
                kv.second.storage ? kv.second.storage->maxConsumerFenceValue : 0ull,
                kv.second.storage ? kv.second.storage->uploadFenceValue : 0ull});
            if (busy > mCompletedFenceValue) return E_PENDING;
        }
        for (const auto& kv : mBuffers)
            if (kv.second.maxConsumerFenceValue > mCompletedFenceValue) return E_PENDING;
        if (!mPendingRetirement.empty()) return E_PENDING;

        Com<IUnknown> identity;
        HRESULT hr = newDevice->QueryInterface(IID_PPV_ARGS(&identity));
        if (FAILED(hr) || !identity) return FAILED(hr) ? hr : E_INVALIDARG;
        mTextures.clear();
        mBuffers.clear();
        mPendingRetirement.clear();
        mRecycledGpuOnlyTextures.clear();
        mDevice = newDevice;
        mDeviceIdentity = std::move(identity);
        mAdapterLuid = newDevice->GetAdapterLuid();
        mDeviceEpoch = newEpoch;
        mCompletedFenceValue = 0;
        ++mStats.epochInvalidations;
        recomputeResidencyMetrics();
        return S_OK;
    }

    HRESULT retire(std::uint64_t completedFenceValue) noexcept
    {
        if (!mDevice || mPoisoned) return E_UNEXPECTED;
        if (completedFenceValue == invalidCompletion)
        {
            mPoisoned = true;
            return DXGI_ERROR_DEVICE_REMOVED;
        }
        if (completedFenceValue < mCompletedFenceValue)
            return E_INVALIDARG;
        mCompletedFenceValue = completedFenceValue;

        for (auto& kv : mTextures)
        {
            auto& storage = kv.second.storage;
            if (storage && storage->uploaded && storage->upload.staging &&
                storage->uploadFenceValue <= mCompletedFenceValue)
            {
                storage->upload.staging.Reset();
                storage->stagingBytes = 0;
                ++mStats.stagingRetirements;
            }
        }

        for (auto it = mPendingRetirement.begin(); it != mPendingRetirement.end();)
        {
            if (it->maxConsumerFenceValue <= mCompletedFenceValue)
            {
                if (it->textureStorage)
                    recycleGpuPublicationTextureIfEligible(*it->textureStorage);
                it = mPendingRetirement.erase(it);
                ++mStats.delayedConsumerRetirements;
            }
            else
            {
                if (it->textureStorage && it->textureStorage->uploaded &&
                    it->textureStorage->upload.staging &&
                    it->textureStorage->uploadFenceValue <= mCompletedFenceValue)
                {
                    it->textureStorage->upload.staging.Reset();
                    it->textureStorage->stagingBytes = 0;
                    ++mStats.stagingRetirements;
                }
                ++it;
            }
        }
        recomputeResidencyMetrics();
        return S_OK;
    }

    bool invalidateAsset(Id resourceId)
    {
        if (!resourceId || mPoisoned) return false;
        bool invalidated = false;
        const auto texIt = mTextures.find(resourceId);
        if (texIt != mTextures.end())
        {
            TextureEntry removed = std::move(texIt->second);
            mTextures.erase(texIt);
            moveTextureEntryToRetirement(std::move(removed));
            ++mStats.mutationsInvalidated;
            invalidated = true;
        }
        const auto bufIt = mBuffers.find(resourceId);
        if (bufIt != mBuffers.end())
        {
            BufferEntry removed = std::move(bufIt->second);
            mBuffers.erase(bufIt);
            moveBufferEntryToRetirement(std::move(removed));
            ++mStats.mutationsInvalidated;
            invalidated = true;
        }
        if (invalidated)
            recomputeResidencyMetrics();
        return invalidated;
    }

    std::size_t consumeMutatedTextures(const std::vector<std::uint32_t>& mutatedIds, bool mutatedAll = false)
    {
        if (mPoisoned) return 0;
        std::size_t count = 0;
        if (mutatedAll)
        {
            for (auto& kv : mTextures)
            {
                moveTextureEntryToRetirement(std::move(kv.second));
                ++count;
                ++mStats.mutationsInvalidated;
            }
            mTextures.clear();
            recomputeResidencyMetrics();
            return count;
        }
        for (std::uint32_t id : mutatedIds)
            if (invalidateAsset(static_cast<Id>(id))) ++count;
        return count;
    }

    HRESULT extendConsumerFence(Id assetId, std::uint64_t delayedConsumerFenceValue) noexcept
    {
        if (!mDevice || mPoisoned) return E_UNEXPECTED;
        if (!assetId || !delayedConsumerFenceValue || delayedConsumerFenceValue == invalidCompletion ||
            delayedConsumerFenceValue <= mCompletedFenceValue)
            return E_INVALIDARG;
        bool matched = false;
        const auto texIt = mTextures.find(assetId);
        if (texIt != mTextures.end())
        {
            addConsumerHold(
                texIt->second.baseConsumerFenceValue,
                texIt->second.maxConsumerFenceValue,
                texIt->second.activeHoldFences,
                delayedConsumerFenceValue);
            if (texIt->second.storage)
            {
                addConsumerHold(
                    texIt->second.storage->baseConsumerFenceValue,
                    texIt->second.storage->maxConsumerFenceValue,
                    texIt->second.storage->activeHoldFences,
                    delayedConsumerFenceValue);
            }
            matched = true;
        }
        const auto bufIt = mBuffers.find(assetId);
        if (bufIt != mBuffers.end())
        {
            addConsumerHold(
                bufIt->second.baseConsumerFenceValue,
                bufIt->second.maxConsumerFenceValue,
                bufIt->second.activeHoldFences,
                delayedConsumerFenceValue);
            matched = true;
        }
        for (auto& hold : mPendingRetirement)
        {
            if (hold.assetId == assetId)
            {
                addConsumerHold(
                    hold.baseConsumerFenceValue,
                    hold.maxConsumerFenceValue,
                    hold.activeHoldFences,
                    delayedConsumerFenceValue);
                if (hold.textureStorage)
                {
                    addConsumerHold(
                        hold.textureStorage->baseConsumerFenceValue,
                        hold.textureStorage->maxConsumerFenceValue,
                        hold.textureStorage->activeHoldFences,
                        delayedConsumerFenceValue);
                }
                matched = true;
            }
        }
        return matched ? S_OK : E_INVALIDARG;
    }

    HRESULT releaseConsumerHoldFence(
        Id assetId,
        std::uint64_t holdFenceValue,
        std::uint64_t finalFenceValue) noexcept
    {
        if (!mDevice || mPoisoned) return E_UNEXPECTED;
        if (!assetId || !holdFenceValue || !finalFenceValue || finalFenceValue == invalidCompletion)
            return E_INVALIDARG;
        bool matched = false;
        const auto texIt = mTextures.find(assetId);
        if (texIt != mTextures.end())
        {
            releaseConsumerHold(
                texIt->second.baseConsumerFenceValue,
                texIt->second.maxConsumerFenceValue,
                texIt->second.activeHoldFences,
                holdFenceValue,
                finalFenceValue);
            if (texIt->second.storage)
            {
                releaseConsumerHold(
                    texIt->second.storage->baseConsumerFenceValue,
                    texIt->second.storage->maxConsumerFenceValue,
                    texIt->second.storage->activeHoldFences,
                    holdFenceValue,
                    finalFenceValue);
            }
            matched = true;
        }
        const auto bufIt = mBuffers.find(assetId);
        if (bufIt != mBuffers.end())
        {
            releaseConsumerHold(
                bufIt->second.baseConsumerFenceValue,
                bufIt->second.maxConsumerFenceValue,
                bufIt->second.activeHoldFences,
                holdFenceValue,
                finalFenceValue);
            matched = true;
        }
        for (auto& hold : mPendingRetirement)
        {
            if (hold.assetId == assetId)
            {
                releaseConsumerHold(
                    hold.baseConsumerFenceValue,
                    hold.maxConsumerFenceValue,
                    hold.activeHoldFences,
                    holdFenceValue,
                    finalFenceValue);
                if (hold.textureStorage)
                {
                    releaseConsumerHold(
                        hold.textureStorage->baseConsumerFenceValue,
                        hold.textureStorage->maxConsumerFenceValue,
                        hold.textureStorage->activeHoldFences,
                        holdFenceValue,
                        finalFenceValue);
                }
                matched = true;
            }
        }
        return matched ? S_OK : E_INVALIDARG;
    }

    bool hasResidentTexture(Id resourceId, std::uint64_t revision = 0) const noexcept
    {
        if (!mDevice || mPoisoned || !resourceId) return false;
        const auto it = mTextures.find(resourceId);
        if (it == mTextures.end() || it->second.deviceEpoch != mDeviceEpoch ||
            !it->second.storage || !it->second.storage->upload.texture)
            return false;
        return revision == 0 || it->second.version == revision;
    }

    std::uint64_t textureMaxConsumerFenceValue(Id resourceId) const noexcept
    {
        const auto it = mTextures.find(resourceId);
        if (it == mTextures.end()) return 0;
        return it->second.maxConsumerFenceValue;
    }

    HRESULT acquireResidentTexture(
        Id resourceId,
        std::uint64_t expectedRevision,
        std::uint64_t consumerFenceValue,
        NativeCachedTextureLease& outLease,
        NativeAssetCacheCheck* outCheck)
    {
        return acquireResidentTexture(
            resourceId,
            expectedRevision,
            consumerFenceValue,
            outLease,
            nullptr,
            SkyTextureRole::Environment,
            outCheck);
    }

    HRESULT acquireResidentTexture(
        Id resourceId,
        std::uint64_t expectedRevision,
        std::uint64_t consumerFenceValue,
        NativeCachedTextureLease& outLease,
        const NativeSamplerStateContract* optionalSamplerOverride = nullptr,
        SkyTextureRole optionalRole = SkyTextureRole::Environment,
        NativeAssetCacheCheck* outCheck = nullptr)
    {
        outLease = {};
        const auto setCheck = [&](NativeAssetCacheCheck c, HRESULT hr) {
            if (outCheck) *outCheck = c;
            return hr;
        };
        if (!mDevice || mPoisoned) return setCheck(NativeAssetCacheCheck::Poisoned, E_UNEXPECTED);
        if (!resourceId || !consumerFenceValue || consumerFenceValue == invalidCompletion ||
            consumerFenceValue <= mCompletedFenceValue)
            return setCheck(NativeAssetCacheCheck::InvalidArgument, E_INVALIDARG);

        const auto it = mTextures.find(resourceId);
        if (it == mTextures.end())
            return setCheck(NativeAssetCacheCheck::InvalidArgument, E_INVALIDARG);

        auto& entry = it->second;
        if (entry.deviceEpoch != mDeviceEpoch ||
            (expectedRevision != 0 && entry.version != expectedRevision) ||
            !entry.storage || !entry.storage->upload.texture)
        {
            return setCheck(NativeAssetCacheCheck::InvalidArgument, E_INVALIDARG);
        }

        if (optionalSamplerOverride)
        {
            SkyTextureSnapshot meta{};
            meta.resource = entry.resourceId;
            meta.revision = entry.version;
            meta.role = optionalRole;
            meta.format = optionalSamplerOverride->format;
            meta.u = optionalSamplerOverride->wrapU;
            meta.v = optionalSamplerOverride->wrapV;
            meta.filter = optionalSamplerOverride->filter;
            meta.lastMip = optionalSamplerOverride->lastMip.has_value()
                ? optionalSamplerOverride->lastMip
                : entry.lastMip;
            SkyTextureMip dummyMip{};
            dummyMip.width = entry.storage->gpuWidth ? entry.storage->gpuWidth : 1u;
            dummyMip.height = entry.storage->gpuHeight ? entry.storage->gpuHeight : 1u;
            meta.mips = {dummyMip};
            entry.role = optionalRole;
            entry.format = optionalSamplerOverride->format;
            entry.wrapU = optionalSamplerOverride->wrapU;
            entry.wrapV = optionalSamplerOverride->wrapV;
            entry.filter = optionalSamplerOverride->filter;
            entry.lastMip = meta.lastMip;
            entry.srv = makeSrvDesc(meta);
            entry.sampler = makeSamplerDesc(meta);
        }

        entry.lastUse = ++mClock;
        recordNormalFence(
            entry.baseConsumerFenceValue,
            entry.maxConsumerFenceValue,
            entry.activeHoldFences,
            consumerFenceValue);
        recordNormalFence(
            entry.storage->baseConsumerFenceValue,
            entry.storage->maxConsumerFenceValue,
            entry.storage->activeHoldFences,
            consumerFenceValue);
        ++mStats.textureHits;
        mStats.logicalReferencedBytes += entry.logicalBytes;
        recomputeResidencyMetrics();

        outLease = {
            entry.resourceId,
            entry.version,
            entry.contentRevision,
            entry.deviceEpoch,
            consumerFenceValue,
            entry.storage->upload.texture.Get(),
            entry.srv,
            entry.sampler,
            storageSharedByOtherEntry(entry.storage.get(), entry.resourceId),
            !entry.storage->uploaded};
        return setCheck(NativeAssetCacheCheck::Ready, S_OK);
    }

    HRESULT acquireTexture(const SkyTextureSnapshot& source, std::uint64_t consumerFenceValue,
        NativeCachedTextureLease& outLease, NativeAssetCacheCheck* outCheck = nullptr)
    {
        outLease = {};
        const auto setCheck = [&](NativeAssetCacheCheck c, HRESULT hr) {
            if (outCheck) *outCheck = c;
            return hr;
        };
        if (!mDevice || mPoisoned) return setCheck(NativeAssetCacheCheck::Poisoned, E_UNEXPECTED);
        if (source.validate() != SkyTextureCheck::Ready || !consumerFenceValue ||
            consumerFenceValue == invalidCompletion || consumerFenceValue <= mCompletedFenceValue)
            return setCheck(NativeAssetCacheCheck::InvalidArgument, E_INVALIDARG);

        const std::uint64_t logicalBytes = skyTextureMipBytes(source);
        const auto existingIt = mTextures.find(source.resource);
        if (existingIt != mTextures.end())
        {
            auto& entry = existingIt->second;
            if (entry.deviceEpoch == mDeviceEpoch &&
                entry.version == source.revision &&
                entry.format == source.format &&
                entry.storage &&
                sameSharedPixelStorageContent(*entry.storage, source))
            {
                if (entry.role != source.role ||
                    entry.wrapU != source.u ||
                    entry.wrapV != source.v ||
                    entry.filter != source.filter ||
                    entry.lastMip != source.lastMip)
                {
                    entry.contentRevision = skyTextureContentRevision(source);
                    entry.role = source.role;
                    entry.wrapU = source.u;
                    entry.wrapV = source.v;
                    entry.filter = source.filter;
                    entry.lastMip = source.lastMip;
                    entry.srv = makeSrvDesc(source);
                    entry.sampler = makeSamplerDesc(source);
                }
                entry.lastUse = ++mClock;
                recordNormalFence(
                    entry.baseConsumerFenceValue,
                    entry.maxConsumerFenceValue,
                    entry.activeHoldFences,
                    consumerFenceValue);
                recordNormalFence(
                    entry.storage->baseConsumerFenceValue,
                    entry.storage->maxConsumerFenceValue,
                    entry.storage->activeHoldFences,
                    consumerFenceValue);
                ++mStats.textureHits;
                mStats.logicalReferencedBytes += logicalBytes;
                recomputeResidencyMetrics();
                outLease = {
                    entry.resourceId,
                    entry.version,
                    entry.contentRevision,
                    entry.deviceEpoch,
                    consumerFenceValue,
                    entry.storage->upload.texture.Get(),
                    entry.srv,
                    entry.sampler,
                    storageSharedByOtherEntry(entry.storage.get(), entry.resourceId),
                    !entry.storage->uploaded};
                return setCheck(NativeAssetCacheCheck::Ready, S_OK);
            }
        }

        const std::uint64_t contentRev = skyTextureContentRevision(source);
        const std::uint64_t pixelHash = computePixelContentHash(source);

        if (existingIt != mTextures.end())
        {
            auto& entry = existingIt->second;
            if (entry.deviceEpoch == mDeviceEpoch &&
                entry.version == source.revision &&
                entry.format == source.format &&
                entry.storage &&
                samePixelStorageContent(*entry.storage, source, pixelHash))
            {
                if (entry.contentRevision != contentRev ||
                    entry.role != source.role ||
                    entry.wrapU != source.u ||
                    entry.wrapV != source.v ||
                    entry.filter != source.filter ||
                    entry.lastMip != source.lastMip)
                {
                    entry.contentRevision = contentRev;
                    entry.role = source.role;
                    entry.wrapU = source.u;
                    entry.wrapV = source.v;
                    entry.filter = source.filter;
                    entry.lastMip = source.lastMip;
                    entry.srv = makeSrvDesc(source);
                    entry.sampler = makeSamplerDesc(source);
                }
                entry.lastUse = ++mClock;
                recordNormalFence(
                    entry.baseConsumerFenceValue,
                    entry.maxConsumerFenceValue,
                    entry.activeHoldFences,
                    consumerFenceValue);
                recordNormalFence(
                    entry.storage->baseConsumerFenceValue,
                    entry.storage->maxConsumerFenceValue,
                    entry.storage->activeHoldFences,
                    consumerFenceValue);
                ++mStats.textureHits;
                mStats.logicalReferencedBytes += logicalBytes;
                recomputeResidencyMetrics();
                outLease = {
                    entry.resourceId,
                    entry.version,
                    entry.contentRevision,
                    entry.deviceEpoch,
                    consumerFenceValue,
                    entry.storage->upload.texture.Get(),
                    entry.srv,
                    entry.sampler,
                    storageSharedByOtherEntry(entry.storage.get(), entry.resourceId),
                    !entry.storage->uploaded};
                return setCheck(NativeAssetCacheCheck::Ready, S_OK);
            }
            // Version, mip chain, format, or pixel data changed -> retire old entry safely.
            TextureEntry oldEntry = std::move(entry);
            mTextures.erase(existingIt);
            moveTextureEntryToRetirement(std::move(oldEntry));
            ++mStats.versionUpgrades;
            recomputeResidencyMetrics();
        }

        // Check if another resident entry in the same epoch has byte-exact pixel & mip storage.
        std::shared_ptr<SharedGpuTextureStorage> sharedStorage;
        for (auto& kv : mTextures)
        {
            if (kv.second.deviceEpoch == mDeviceEpoch && kv.second.storage &&
                samePixelStorageContent(*kv.second.storage, source, pixelHash))
            {
                sharedStorage = kv.second.storage;
                break;
            }
        }

        while (mTextures.size() >= mBudget.maxEntries)
        {
            if (!evictOneIdleTexture())
                return setCheck(NativeAssetCacheCheck::InFlightProtected, E_OUTOFMEMORY);
        }

        bool isSharedHit = false;
        if (sharedStorage)
        {
            isSharedHit = true;
            ++mStats.byteExactSharedHits;
        }
        else
        {
            if (logicalBytes > mBudget.maxResidentBytes)
                return setCheck(NativeAssetCacheCheck::ResidentBudgetExhausted, E_OUTOFMEMORY);
            while (mStats.uniqueGpuResidentBytes + mStats.pendingRetirementBytes + logicalBytes >
                   mBudget.maxResidentBytes)
            {
                if (!evictOneIdleAsset())
                    return setCheck(NativeAssetCacheCheck::ResidentBudgetExhausted, E_OUTOFMEMORY);
            }

            SkyTextureUpload upload;
            HRESULT hr = upload.create(mDevice.Get(), source);
            if (FAILED(hr)) return setCheck(NativeAssetCacheCheck::InvalidArgument, hr);
            const std::uint64_t stagingBytes = upload.staging ? upload.staging->GetDesc().Width : 0ull;
            if (mStats.pendingUploadStagingBytes + stagingBytes > mBudget.maxStagingBytes)
                return setCheck(NativeAssetCacheCheck::StagingBudgetExhausted, E_OUTOFMEMORY);

            sharedStorage = std::make_shared<SharedGpuTextureStorage>();
            sharedStorage->primaryResourceId = source.resource;
            sharedStorage->pixelContentHash = pixelHash;
            sharedStorage->deviceEpoch = mDeviceEpoch;
            sharedStorage->format = source.format;
            sharedStorage->mips = source.mips;
            for (auto& mip : sharedStorage->mips) mip.bytes.share();
            sharedStorage->upload = std::move(upload);
            sharedStorage->gpuBytes = logicalBytes;
            sharedStorage->stagingBytes = stagingBytes;
            sharedStorage->uploadFenceValue = consumerFenceValue;
            recordNormalFence(
                sharedStorage->baseConsumerFenceValue,
                sharedStorage->maxConsumerFenceValue,
                sharedStorage->activeHoldFences,
                consumerFenceValue);
            sharedStorage->uploaded = false;
            ++mStats.textureMisses;
        }

        TextureEntry entry;
        entry.resourceId = source.resource;
        entry.version = source.revision;
        entry.contentRevision = contentRev;
        entry.deviceEpoch = mDeviceEpoch;
        entry.role = source.role;
        entry.format = source.format;
        entry.wrapU = source.u;
        entry.wrapV = source.v;
        entry.filter = source.filter;
        entry.lastMip = source.lastMip;
        entry.srv = makeSrvDesc(source);
        entry.sampler = makeSamplerDesc(source);
        entry.storage = sharedStorage;
        entry.logicalBytes = logicalBytes;
        entry.lastUse = ++mClock;
        recordNormalFence(
            entry.baseConsumerFenceValue,
            entry.maxConsumerFenceValue,
            entry.activeHoldFences,
            consumerFenceValue);
        recordNormalFence(
            sharedStorage->baseConsumerFenceValue,
            sharedStorage->maxConsumerFenceValue,
            sharedStorage->activeHoldFences,
            consumerFenceValue);

        auto& stored = mTextures[source.resource];
        stored = std::move(entry);
        mStats.logicalReferencedBytes += logicalBytes;
        recomputeResidencyMetrics();

        outLease = {
            stored.resourceId,
            stored.version,
            stored.contentRevision,
            stored.deviceEpoch,
            consumerFenceValue,
            stored.storage->upload.texture.Get(),
            stored.srv,
            stored.sampler,
            isSharedHit || storageSharedByOtherEntry(stored.storage.get(), stored.resourceId),
            !stored.storage->uploaded};
        return setCheck(NativeAssetCacheCheck::Ready, S_OK);
    }

    // Opt-in import of an opaque, CPU-observed completed COMPUTE product.
    // This scalar is ONLY the cache's existing DIRECT consumer domain; it is
    // never a producer COMPUTE value and never proves finalization.
    HRESULT registerFinalizedGpuTexture(const NativeFinalizedTexture& completed,
        std::uint64_t directConsumerFenceValue, NativeCachedTextureLease& outLease,
        NativeAssetCacheCheck* outCheck = nullptr)
    {
        outLease = {};
        const auto result = [&](NativeAssetCacheCheck check, HRESULT hr) {
            if (outCheck) *outCheck = check;
            return hr;
        };
        if (!mDevice || mPoisoned) return result(NativeAssetCacheCheck::Poisoned, E_UNEXPECTED);
        if (!completed.valid() || !directConsumerFenceValue || directConsumerFenceValue == invalidCompletion ||
            directConsumerFenceValue < mCompletedFenceValue)
            return result(NativeAssetCacheCheck::InvalidArgument, E_INVALIDARG);
        const auto& info = completed.info();
        NativeTextureMipLayout layout;
        if (!makeNativeTextureMipLayout(info.width, info.height, info.mipMode, layout))
            return result(NativeAssetCacheCheck::InvalidArgument, E_INVALIDARG);
        if (info.deviceEpoch != mDeviceEpoch) return result(NativeAssetCacheCheck::StaleEpoch, E_INVALIDARG);
        if (!completed.matchesDevice(mDevice.Get())) return result(NativeAssetCacheCheck::DeviceMismatch, E_INVALIDARG);
        const auto health = mDevice->GetDeviceRemovedReason();
        if (FAILED(health))
        {
            mPoisoned = true; // Known loss revokes readiness while retaining all storage.
            return result(NativeAssetCacheCheck::Poisoned, health);
        }
        const auto desc = completed.resource()->GetDesc();
        D3D12_HEAP_PROPERTIES heap{};
        if (FAILED(completed.resource()->GetHeapProperties(&heap, nullptr)) || heap.Type != D3D12_HEAP_TYPE_DEFAULT ||
            desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.Width != info.width || desc.Height != info.height ||
            desc.DepthOrArraySize != 1 || desc.MipLevels != info.mipLevels || desc.Format != DXGI_FORMAT_R32G32B32A32_FLOAT ||
            desc.SampleDesc.Count != 1 || desc.SampleDesc.Quality != 0 ||
            (desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS) == 0)
            return result(NativeAssetCacheCheck::InvalidArgument, E_INVALIDARG);
        const auto allocation = mDevice->GetResourceAllocationInfo(0, 1, &desc);
        if (!allocation.SizeInBytes || allocation.SizeInBytes == invalidCompletion || allocation.SizeInBytes != info.allocationBytes)
            return result(NativeAssetCacheCheck::InvalidArgument, E_INVALIDARG);
        const auto existing = mTextures.find(info.resource);
        const bool replacing = existing != mTextures.end();
        if (replacing && info.revision <= existing->second.version)
        {
            auto& entry = existing->second;
            if (info.revision != entry.version || !entry.storage || !entry.storage->finalizedOwner.samePublication(completed))
                return result(NativeAssetCacheCheck::InvalidArgument, E_INVALIDARG);
            recordNormalFence(entry.baseConsumerFenceValue,entry.maxConsumerFenceValue,entry.activeHoldFences,directConsumerFenceValue);
            recordNormalFence(entry.storage->baseConsumerFenceValue,entry.storage->maxConsumerFenceValue,
                entry.storage->activeHoldFences,directConsumerFenceValue);
            entry.lastUse = ++mClock;
            outLease = {entry.resourceId,entry.version,entry.contentRevision,entry.deviceEpoch,directConsumerFenceValue,
                entry.storage->upload.texture.Get(),entry.srv,entry.sampler,true,false};
            return result(NativeAssetCacheCheck::Ready, S_OK);
        }
        if (!replacing && mTextures.size() >= mBudget.maxEntries)
            return result(NativeAssetCacheCheck::InFlightProtected, E_OUTOFMEMORY);
        // OLD remains charged and untouched while NEW is admitted. Failed typed
        // imports perform no eviction, retirement or destructive version switch.
        const auto limit = mBudget.maxResidentBytes;
        const auto resident = mStats.uniqueGpuResidentBytes, retiring = mStats.pendingRetirementBytes;
        if (resident > limit || retiring > limit - resident || info.allocationBytes > limit - resident - retiring)
            return result(NativeAssetCacheCheck::ResidentBudgetExhausted, E_OUTOFMEMORY);
        try
        {
            auto storage = std::make_shared<SharedGpuTextureStorage>();
            storage->primaryResourceId = info.resource; storage->deviceEpoch = info.deviceEpoch;
            storage->format = SkyTextureFormat::LinearRGBA32F;
            storage->finalizedOwner = completed;
            storage->upload.texture = completed.resource();
            storage->gpuBytes = info.allocationBytes; storage->stagingBytes = 0;
            storage->uploadFenceValue = 0; // Producer completion is already witnessed by the opaque token.
            storage->gpuWidth = info.width; storage->gpuHeight = info.height;
            storage->uploaded = true; storage->gpuOnlyResident = true;
            recordNormalFence(storage->baseConsumerFenceValue,storage->maxConsumerFenceValue,
                storage->activeHoldFences,directConsumerFenceValue);
            // Identity of this product, not a hash of nonexistent CPU pixels.
            std::uint64_t content = 1469598103934665603ull;
            for (const auto word : {info.owner,info.serial,info.deviceEpoch,info.resource,info.revision})
            { content ^= word; content *= 1099511628211ull; }
            if (!content) content = 1;
            storage->pixelContentHash = content;
            SkyTextureSnapshot metadata{};
            metadata.resource = info.resource; metadata.revision = info.revision;
            metadata.role = info.role; metadata.format = SkyTextureFormat::LinearRGBA32F;
            metadata.u = info.wrapU; metadata.v = info.wrapV; metadata.filter = info.filter;
            metadata.lastMip = info.mipLevels - 1;
            metadata.mips.reserve(layout.count);
            for (std::uint32_t level = 0; level < layout.count; ++level)
            {
                SkyTextureMip dimensions{};
                dimensions.width = layout.levels[level].width; dimensions.height = layout.levels[level].height;
                metadata.mips.push_back(std::move(dimensions)); // Dimensions only, never CPU pixel backing.
            }
            TextureEntry next;
            next.resourceId = info.resource; next.version = info.revision; next.contentRevision = content;
            next.deviceEpoch = info.deviceEpoch; next.role = info.role; next.format = SkyTextureFormat::LinearRGBA32F;
            next.wrapU = info.wrapU; next.wrapV = info.wrapV; next.filter = info.filter; next.lastMip = info.mipLevels - 1;
            next.srv = completed.srv(); next.sampler = makeSamplerDesc(metadata); next.storage = std::move(storage);
            next.logicalBytes = info.logicalBytes;
            recordNormalFence(next.baseConsumerFenceValue,next.maxConsumerFenceValue,next.activeHoldFences,directConsumerFenceValue);
            RetiredResourceHold retirement;
            bool needsRetirement = false;
            std::uint64_t oldLogicalBytes = 0;
            if (replacing)
            {
                const auto& old = existing->second; oldLogicalBytes = old.logicalBytes;
                if (old.storage && !storageSharedByOtherEntry(old.storage.get(),old.resourceId))
                {
                    const auto required = std::max({old.maxConsumerFenceValue,old.storage->maxConsumerFenceValue,old.storage->uploadFenceValue});
                    needsRetirement = required > mCompletedFenceValue;
                    if (needsRetirement)
                    {
                        retirement.assetId = old.resourceId; retirement.textureStorage = old.storage;
                        retirement.gpuBytes = old.storage->gpuBytes;
                        retirement.baseConsumerFenceValue = std::max({old.baseConsumerFenceValue,
                            old.storage->baseConsumerFenceValue,old.storage->uploadFenceValue});
                        retirement.activeHoldFences = old.activeHoldFences;
                        for (auto hold : old.storage->activeHoldFences)
                            if (std::find(retirement.activeHoldFences.begin(),retirement.activeHoldFences.end(),hold) == retirement.activeHoldFences.end())
                                retirement.activeHoldFences.push_back(hold);
                        recordNormalFence(retirement.baseConsumerFenceValue,retirement.maxConsumerFenceValue,
                            retirement.activeHoldFences,retirement.baseConsumerFenceValue);
                        retirement.maxConsumerFenceValue = std::max(retirement.maxConsumerFenceValue,required);
                        mPendingRetirement.reserve(mPendingRetirement.size() + 1);
                    }
                }
            }
            static_assert(std::is_nothrow_move_assignable<TextureEntry>::value, "Typed import commit must not throw");
            static_assert(std::is_nothrow_move_constructible<RetiredResourceHold>::value, "Retirement commit must not throw");
            // try_emplace may allocate, but failure leaves the old map intact.
            // All work after successful insertion/replacement is no-fail.
            auto destination = replacing ? existing : mTextures.try_emplace(info.resource).first;
            destination->second = std::move(next);
            if (needsRetirement) mPendingRetirement.push_back(std::move(retirement));
            auto& stored = destination->second;
            stored.lastUse = ++mClock;
            if (replacing) ++mStats.versionUpgrades;
            ++mStats.gpuDirectPublications;
            mStats.logicalReferencedBytes = mStats.logicalReferencedBytes - oldLogicalBytes + info.logicalBytes;
            recomputeResidencyMetrics();
            outLease = {stored.resourceId,stored.version,stored.contentRevision,stored.deviceEpoch,directConsumerFenceValue,
                stored.storage->upload.texture.Get(),stored.srv,stored.sampler,false,false};
            return result(NativeAssetCacheCheck::Ready, S_OK);
        }
        catch (const std::bad_alloc&) { return result(NativeAssetCacheCheck::ResidentBudgetExhausted, E_OUTOFMEMORY); }
    }

    // Registers a GPU-resident DEFAULT-heap texture populated directly on the GPU command
    // queue without any CPU readback or CPU mip byte storage (used in M4 NormalProduction mode).
    HRESULT registerGpuOnlyRenderedTexture(
        Id resourceId,
        std::uint64_t revision,
        std::uint32_t width,
        std::uint32_t height,
        SkyTextureFormat format,
        SkyTextureRole role,
        SkyTextureWrap wrapU,
        SkyTextureWrap wrapV,
        SkyTextureFilter filter,
        ID3D12Resource* gpuResidentTexture,
        std::uint64_t producerFenceValue,
        NativeCachedTextureLease& outLease,
        NativeAssetCacheCheck* outCheck = nullptr)
    {
        outLease = {};
        const auto setCheck = [&](NativeAssetCacheCheck c, HRESULT hr) {
            if (outCheck) *outCheck = c;
            return hr;
        };
        if (!mDevice || mPoisoned) return setCheck(NativeAssetCacheCheck::Poisoned, E_UNEXPECTED);
        if (!resourceId || !revision || !width || !height || width > 16384u || height > 16384u ||
            !gpuResidentTexture || !producerFenceValue || producerFenceValue == invalidCompletion ||
            producerFenceValue < mCompletedFenceValue)
        {
            return setCheck(NativeAssetCacheCheck::InvalidArgument, E_INVALIDARG);
        }

        const std::uint64_t bytesPerPixel =
            (format == SkyTextureFormat::LinearRGBA32F) ? 16ull : 4ull;
        const std::uint64_t logicalBytes =
            static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height) * bytesPerPixel;

        std::uint64_t contentRev = 1469598103934665603ull;
        const auto mixWord = [&](std::uint64_t v) {
            for (unsigned s = 0; s < 64; s += 8)
            {
                contentRev ^= static_cast<std::uint8_t>(v >> s);
                contentRev *= 1099511628211ull;
            }
        };
        mixWord(resourceId);
        mixWord(revision);
        mixWord(width);
        mixWord(height);
        mixWord(static_cast<unsigned>(format));
        mixWord(static_cast<unsigned>(role));
        mixWord(static_cast<unsigned>(wrapU));
        mixWord(static_cast<unsigned>(wrapV));
        mixWord(static_cast<unsigned>(filter));
        if (!contentRev) contentRev = 1;

        const auto existingIt = mTextures.find(resourceId);
        if (existingIt != mTextures.end())
        {
            TextureEntry oldEntry = std::move(existingIt->second);
            mTextures.erase(existingIt);
            moveTextureEntryToRetirement(std::move(oldEntry));
            ++mStats.versionUpgrades;
            recomputeResidencyMetrics();
        }

        while (mTextures.size() >= mBudget.maxEntries)
        {
            if (!evictOneIdleTexture())
                return setCheck(NativeAssetCacheCheck::InFlightProtected, E_OUTOFMEMORY);
        }
        if (logicalBytes > mBudget.maxResidentBytes)
            return setCheck(NativeAssetCacheCheck::ResidentBudgetExhausted, E_OUTOFMEMORY);
        while (mStats.uniqueGpuResidentBytes + mStats.pendingRetirementBytes + logicalBytes >
               mBudget.maxResidentBytes)
        {
            if (!evictOneIdleAsset())
                return setCheck(NativeAssetCacheCheck::ResidentBudgetExhausted, E_OUTOFMEMORY);
        }

        auto sharedStorage = std::make_shared<SharedGpuTextureStorage>();
        sharedStorage->primaryResourceId = resourceId;
        sharedStorage->pixelContentHash = contentRev;
        sharedStorage->deviceEpoch = mDeviceEpoch;
        sharedStorage->format = format;
        sharedStorage->upload.texture = gpuResidentTexture;
        sharedStorage->upload.staging.Reset();
        sharedStorage->gpuBytes = logicalBytes;
        sharedStorage->stagingBytes = 0;
        sharedStorage->uploadFenceValue = producerFenceValue;
        recordNormalFence(
            sharedStorage->baseConsumerFenceValue,
            sharedStorage->maxConsumerFenceValue,
            sharedStorage->activeHoldFences,
            producerFenceValue);
        sharedStorage->gpuWidth = width;
        sharedStorage->gpuHeight = height;
        sharedStorage->uploaded = true;
        sharedStorage->gpuOnlyResident = true;
        ++mStats.gpuDirectPublications;

        SkyTextureSnapshot meta{};
        meta.resource = resourceId;
        meta.revision = revision;
        meta.role = role;
        meta.format = format;
        meta.u = wrapU;
        meta.v = wrapV;
        meta.filter = filter;
        meta.lastMip = 0;
        SkyTextureMip dummyMip{};
        dummyMip.width = width;
        dummyMip.height = height;
        meta.mips = {dummyMip};

        TextureEntry entry;
        entry.resourceId = resourceId;
        entry.version = revision;
        entry.contentRevision = contentRev;
        entry.deviceEpoch = mDeviceEpoch;
        entry.role = role;
        entry.format = format;
        entry.wrapU = wrapU;
        entry.wrapV = wrapV;
        entry.filter = filter;
        entry.lastMip = 0u;
        entry.srv = makeSrvDesc(meta);
        entry.sampler = makeSamplerDesc(meta);
        entry.storage = sharedStorage;
        entry.logicalBytes = logicalBytes;
        entry.lastUse = ++mClock;
        recordNormalFence(
            entry.baseConsumerFenceValue,
            entry.maxConsumerFenceValue,
            entry.activeHoldFences,
            producerFenceValue);

        auto& stored = mTextures[resourceId];
        stored = std::move(entry);
        mStats.logicalReferencedBytes += logicalBytes;
        recomputeResidencyMetrics();

        outLease = {
            stored.resourceId,
            stored.version,
            stored.contentRevision,
            stored.deviceEpoch,
            producerFenceValue,
            stored.storage->upload.texture.Get(),
            stored.srv,
            stored.sampler,
            false,
            false};
        return setCheck(NativeAssetCacheCheck::Ready, S_OK);
    }

    // Registers a GPU-resident DEFAULT-heap texture populated directly on the GPU command
    // queue (e.g. auxiliary shadow, probe, impostor, or planar mirror pass output) with zero
    // CPU-to-GPU upload staging buffer.
    HRESULT registerGpuRenderedTexture(
        const SkyTextureSnapshot& source,
        ID3D12Resource* gpuResidentTexture,
        std::uint64_t producerFenceValue,
        NativeCachedTextureLease& outLease,
        NativeAssetCacheCheck* outCheck = nullptr)
    {
        outLease = {};
        const auto setCheck = [&](NativeAssetCacheCheck c, HRESULT hr) {
            if (outCheck) *outCheck = c;
            return hr;
        };
        if (!mDevice || mPoisoned) return setCheck(NativeAssetCacheCheck::Poisoned, E_UNEXPECTED);
        if (!gpuResidentTexture || source.validate() != SkyTextureCheck::Ready ||
            !producerFenceValue || producerFenceValue == invalidCompletion ||
            producerFenceValue < mCompletedFenceValue)
            return setCheck(NativeAssetCacheCheck::InvalidArgument, E_INVALIDARG);

        const std::uint64_t contentRev = skyTextureContentRevision(source);
        const std::uint64_t pixelHash = computePixelContentHash(source);
        const std::uint64_t logicalBytes = skyTextureMipBytes(source);

        const auto existingIt = mTextures.find(source.resource);
        if (existingIt != mTextures.end())
        {
            TextureEntry oldEntry = std::move(existingIt->second);
            mTextures.erase(existingIt);
            moveTextureEntryToRetirement(std::move(oldEntry));
            ++mStats.versionUpgrades;
            recomputeResidencyMetrics();
        }

        while (mTextures.size() >= mBudget.maxEntries)
        {
            if (!evictOneIdleTexture())
                return setCheck(NativeAssetCacheCheck::InFlightProtected, E_OUTOFMEMORY);
        }
        if (logicalBytes > mBudget.maxResidentBytes)
            return setCheck(NativeAssetCacheCheck::ResidentBudgetExhausted, E_OUTOFMEMORY);
        while (mStats.uniqueGpuResidentBytes + mStats.pendingRetirementBytes + logicalBytes >
               mBudget.maxResidentBytes)
        {
            if (!evictOneIdleAsset())
                return setCheck(NativeAssetCacheCheck::ResidentBudgetExhausted, E_OUTOFMEMORY);
        }

        auto sharedStorage = std::make_shared<SharedGpuTextureStorage>();
        sharedStorage->primaryResourceId = source.resource;
        sharedStorage->pixelContentHash = pixelHash;
        sharedStorage->deviceEpoch = mDeviceEpoch;
        sharedStorage->format = source.format;
        sharedStorage->mips = source.mips;
        for (auto& mip : sharedStorage->mips) mip.bytes.share();
        sharedStorage->upload.texture = gpuResidentTexture;
        sharedStorage->upload.staging.Reset();
        sharedStorage->gpuBytes = logicalBytes;
        sharedStorage->stagingBytes = 0;
        sharedStorage->uploadFenceValue = producerFenceValue;
        recordNormalFence(
            sharedStorage->baseConsumerFenceValue,
            sharedStorage->maxConsumerFenceValue,
            sharedStorage->activeHoldFences,
            producerFenceValue);
        sharedStorage->gpuWidth = source.mips[0].width;
        sharedStorage->gpuHeight = source.mips[0].height;
        sharedStorage->uploaded = true;
        ++mStats.gpuDirectPublications;

        TextureEntry entry;
        entry.resourceId = source.resource;
        entry.version = source.revision;
        entry.contentRevision = contentRev;
        entry.deviceEpoch = mDeviceEpoch;
        entry.role = source.role;
        entry.format = source.format;
        entry.wrapU = source.u;
        entry.wrapV = source.v;
        entry.filter = source.filter;
        entry.lastMip = source.lastMip;
        entry.srv = makeSrvDesc(source);
        entry.sampler = makeSamplerDesc(source);
        entry.storage = sharedStorage;
        entry.logicalBytes = logicalBytes;
        entry.lastUse = ++mClock;
        recordNormalFence(
            entry.baseConsumerFenceValue,
            entry.maxConsumerFenceValue,
            entry.activeHoldFences,
            producerFenceValue);

        auto& stored = mTextures[source.resource];
        stored = std::move(entry);
        mStats.logicalReferencedBytes += logicalBytes;
        recomputeResidencyMetrics();

        outLease = {
            stored.resourceId,
            stored.version,
            stored.contentRevision,
            stored.deviceEpoch,
            producerFenceValue,
            stored.storage->upload.texture.Get(),
            stored.srv,
            stored.sampler,
            false,
            false};
        return setCheck(NativeAssetCacheCheck::Ready, S_OK);
    }

    bool hasResidentVertexBuffer(Id bufferId, std::uint64_t revision = 0) const noexcept
    {
        if (!mDevice || mPoisoned || !bufferId) return false;
        const auto it = mBuffers.find(bufferId);
        if (it == mBuffers.end() || it->second.deviceEpoch != mDeviceEpoch ||
            !it->second.vertexBuffer || !it->second.indexBuffer)
            return false;
        return revision == 0 || it->second.revision == revision;
    }

    HRESULT acquireResidentVertexBuffer(
        Id bufferId,
        std::uint64_t expectedRevision,
        std::uint64_t consumerFenceValue,
        NativeCachedBufferLease& outLease,
        NativeAssetCacheCheck* outCheck = nullptr)
    {
        outLease = {};
        const auto setCheck = [&](NativeAssetCacheCheck c, HRESULT hr) {
            if (outCheck) *outCheck = c;
            return hr;
        };
        if (!mDevice || mPoisoned) return setCheck(NativeAssetCacheCheck::Poisoned, E_UNEXPECTED);
        if (!bufferId || !consumerFenceValue || consumerFenceValue == invalidCompletion ||
            consumerFenceValue <= mCompletedFenceValue)
            return setCheck(NativeAssetCacheCheck::InvalidArgument, E_INVALIDARG);

        const auto it = mBuffers.find(bufferId);
        if (it == mBuffers.end())
            return setCheck(NativeAssetCacheCheck::InvalidArgument, E_INVALIDARG);

        auto& entry = it->second;
        if (entry.deviceEpoch != mDeviceEpoch ||
            (expectedRevision != 0 && entry.revision != expectedRevision) ||
            !entry.vertexBuffer || !entry.indexBuffer || !entry.cpuPayload)
        {
            return setCheck(NativeAssetCacheCheck::InvalidArgument, E_INVALIDARG);
        }

        entry.lastUse = ++mClock;
        recordNormalFence(
            entry.baseConsumerFenceValue,
            entry.maxConsumerFenceValue,
            entry.activeHoldFences,
            consumerFenceValue);
        ++mStats.bufferHits;
        mStats.logicalReferencedBytes += entry.gpuBytes;
        recomputeResidencyMetrics();

        outLease = {
            entry.bufferId,
            entry.revision,
            entry.deviceEpoch,
            consumerFenceValue,
            entry.vertexBuffer.Get(),
            entry.indexBuffer.Get(),
            entry.vertexView,
            entry.indexView,
            static_cast<std::uint32_t>(entry.cpuPayload->vertices.size()),
            static_cast<std::uint32_t>(entry.cpuPayload->indices.size())};
        return setCheck(NativeAssetCacheCheck::Ready, S_OK);
    }

    HRESULT acquireVertexBuffer(const NativeVertexBufferContract& source,
        std::uint64_t consumerFenceValue, NativeCachedBufferLease& outLease,
        NativeAssetCacheCheck* outCheck = nullptr)
    {
        outLease = {};
        const auto setCheck = [&](NativeAssetCacheCheck c, HRESULT hr) {
            if (outCheck) *outCheck = c;
            return hr;
        };
        if (!mDevice || mPoisoned) return setCheck(NativeAssetCacheCheck::Poisoned, E_UNEXPECTED);
        if (!source.valid() || !consumerFenceValue || consumerFenceValue == invalidCompletion ||
            consumerFenceValue <= mCompletedFenceValue)
            return setCheck(NativeAssetCacheCheck::InvalidArgument, E_INVALIDARG);

        const std::uint64_t bytes = source.byteSize();
        const auto existingIt = mBuffers.find(source.bufferId);
        if (existingIt != mBuffers.end())
        {
            auto& entry = existingIt->second;
            if (entry.deviceEpoch == mDeviceEpoch &&
                entry.revision == source.revision &&
                entry.cpuPayload &&
                entry.cpuPayload->vertices.size() == source.vertices.size() &&
                entry.cpuPayload->indices == source.indices &&
                std::memcmp(entry.cpuPayload->vertices.data(), source.vertices.data(),
                    source.vertices.size() * sizeof(GrassVertex)) == 0)
            {
                entry.lastUse = ++mClock;
                recordNormalFence(
                    entry.baseConsumerFenceValue,
                    entry.maxConsumerFenceValue,
                    entry.activeHoldFences,
                    consumerFenceValue);
                ++mStats.bufferHits;
                mStats.logicalReferencedBytes += bytes;
                recomputeResidencyMetrics();
                outLease = {
                    entry.bufferId,
                    entry.revision,
                    entry.deviceEpoch,
                    consumerFenceValue,
                    entry.vertexBuffer.Get(),
                    entry.indexBuffer.Get(),
                    entry.vertexView,
                    entry.indexView,
                    static_cast<std::uint32_t>(entry.cpuPayload->vertices.size()),
                    static_cast<std::uint32_t>(entry.cpuPayload->indices.size())};
                return setCheck(NativeAssetCacheCheck::Ready, S_OK);
            }
            moveBufferEntryToRetirement(std::move(entry));
            mBuffers.erase(existingIt);
            ++mStats.versionUpgrades;
            recomputeResidencyMetrics();
        }

        if (bytes > mBudget.maxResidentBytes)
            return setCheck(NativeAssetCacheCheck::ResidentBudgetExhausted, E_OUTOFMEMORY);
        if (mStats.uniqueGpuResidentBytes + mStats.pendingRetirementBytes + bytes > mBudget.maxResidentBytes)
        {
            while (mStats.uniqueGpuResidentBytes + mStats.pendingRetirementBytes + bytes >
                   mBudget.maxResidentBytes)
            {
                if (!evictOneIdleAsset())
                    return setCheck(NativeAssetCacheCheck::ResidentBudgetExhausted, E_OUTOFMEMORY);
            }
        }

        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_UPLOAD;
        const auto makeUpload = [&](UINT64 byteSize, const void* data, Com<ID3D12Resource>& out) -> HRESULT {
            D3D12_RESOURCE_DESC desc{};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width = byteSize;
            desc.Height = desc.DepthOrArraySize = desc.MipLevels = 1;
            desc.SampleDesc.Count = 1;
            desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            HRESULT hr = mDevice->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&out));
            if (FAILED(hr)) return hr;
            void* mapped = nullptr;
            const D3D12_RANGE empty{0, 0};
            hr = out->Map(0, &empty, &mapped);
            if (FAILED(hr)) return hr;
            std::memcpy(mapped, data, static_cast<std::size_t>(byteSize));
            const D3D12_RANGE written{0, static_cast<SIZE_T>(byteSize)};
            out->Unmap(0, &written);
            return S_OK;
        };

        const UINT64 vBytes = source.vertices.size() * sizeof(GrassVertex);
        const UINT64 iBytes = source.indices.size() * sizeof(std::uint32_t);
        BufferEntry entry;
        HRESULT hr = makeUpload(vBytes, source.vertices.data(), entry.vertexBuffer);
        if (FAILED(hr)) return setCheck(NativeAssetCacheCheck::InvalidArgument, hr);
        hr = makeUpload(iBytes, source.indices.data(), entry.indexBuffer);
        if (FAILED(hr)) return setCheck(NativeAssetCacheCheck::InvalidArgument, hr);

        auto payload = std::make_shared<SharedCpuBufferPayload>();
        payload->vertices = source.vertices;
        payload->indices = source.indices;
        entry.bufferId = source.bufferId;
        entry.revision = source.revision;
        entry.deviceEpoch = mDeviceEpoch;
        entry.cpuPayload = std::move(payload);
        entry.vertexView = {entry.vertexBuffer->GetGPUVirtualAddress(),
            static_cast<UINT>(vBytes), sizeof(GrassVertex)};
        entry.indexView = {entry.indexBuffer->GetGPUVirtualAddress(),
            static_cast<UINT>(iBytes), DXGI_FORMAT_R32_UINT};
        entry.gpuBytes = bytes;
        entry.lastUse = ++mClock;
        recordNormalFence(
            entry.baseConsumerFenceValue,
            entry.maxConsumerFenceValue,
            entry.activeHoldFences,
            consumerFenceValue);

        auto& stored = mBuffers[source.bufferId];
        stored = std::move(entry);
        ++mStats.bufferMisses;
        mStats.logicalReferencedBytes += bytes;
        recomputeResidencyMetrics();

        outLease = {
            stored.bufferId,
            stored.revision,
            stored.deviceEpoch,
            consumerFenceValue,
            stored.vertexBuffer.Get(),
            stored.indexBuffer.Get(),
            stored.vertexView,
            stored.indexView,
            static_cast<std::uint32_t>(stored.cpuPayload->vertices.size()),
            static_cast<std::uint32_t>(stored.cpuPayload->indices.size())};
        return setCheck(NativeAssetCacheCheck::Ready, S_OK);
    }

    HRESULT recordPendingUploads(ID3D12GraphicsCommandList* list, std::uint64_t uploadFenceValue,
        unsigned* outRecordedCount = nullptr)
    {
        if (outRecordedCount) *outRecordedCount = 0;
        if (!mDevice || mPoisoned) return E_UNEXPECTED;
        if (!list || list->GetType() != D3D12_COMMAND_LIST_TYPE_DIRECT ||
            !uploadFenceValue || uploadFenceValue == invalidCompletion ||
            uploadFenceValue <= mCompletedFenceValue)
            return E_INVALIDARG;
        Com<ID3D12Device> listDev;
        if (FAILED(list->GetDevice(IID_PPV_ARGS(&listDev))) || !matchesDevice(listDev.Get()))
            return E_INVALIDARG;

        unsigned recorded = 0;
        std::vector<D3D12_RESOURCE_BARRIER> postCopyBarriers;
        postCopyBarriers.reserve(mTextures.size());
        for (auto& kv : mTextures)
        {
            auto& storage = kv.second.storage;
            if (!storage || storage->uploaded) continue;
            D3D12_RESOURCE_BARRIER barrier{};
            if (!storage->upload.recordCopyOnly(list, barrier))
            {
                mPoisoned = true;
                return E_UNEXPECTED;
            }
            postCopyBarriers.push_back(barrier);
            storage->uploaded = true;
            storage->uploadFenceValue = std::max(storage->uploadFenceValue, uploadFenceValue);
            ++recorded;
        }
        if (!postCopyBarriers.empty())
        {
            list->ResourceBarrier(
                static_cast<UINT>(postCopyBarriers.size()),
                postCopyBarriers.data());
        }
        if (outRecordedCount) *outRecordedCount = recorded;
        return S_OK;
    }

    NativeAssetResidencyReport queryResidency() const noexcept
    {
        NativeAssetResidencyReport report = mStats;
        PROCESS_MEMORY_COUNTERS pmc{};
        pmc.cb = sizeof(pmc);
        if (::K32GetProcessMemoryInfo(::GetCurrentProcess(), &pmc, sizeof(pmc)))
            report.processWorkingSetBytes = static_cast<std::uint64_t>(pmc.WorkingSetSize);

        Com<IDXGIFactory4> factory;
        if (SUCCEEDED(::CreateDXGIFactory1(IID_PPV_ARGS(&factory))) && factory)
        {
            Com<IDXGIAdapter> adapter;
            if (SUCCEEDED(factory->EnumAdapterByLuid(mAdapterLuid, IID_PPV_ARGS(&adapter))) && adapter)
            {
                Com<IDXGIAdapter3> adapter3;
                if (SUCCEEDED(adapter.As(&adapter3)) && adapter3)
                {
                    DXGI_QUERY_VIDEO_MEMORY_INFO info{};
                    if (SUCCEEDED(adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info)))
                    {
                        report.dxgiLocalUsageBytes = info.CurrentUsage;
                        report.dxgiLocalBudgetBytes = info.Budget;
                    }
                }
            }
        }
        return report;
    }
};

inline NativeAssetCache& processNativeAssetCache() noexcept
{
    static NativeAssetCache sCache;
    return sCache;
}
}
