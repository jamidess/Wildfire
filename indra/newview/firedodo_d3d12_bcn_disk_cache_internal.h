// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_d3d12_cutover_internal.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

class LLViewerFetchedTexture;

namespace firedodo_d3d12_cutover
{
    struct D3D12WorldTexMipSubresourceInfo
    {
        U32 width = 0u;
        U32 height = 0u;
        U32 rowCount = 0u;
        U32 rawRowBytes = 0u;
        U32 rowPitch = 0u;
        U32 sliceBytes = 0u;
        U32 uploadOffset = 0u;
    };

    // A 2048-wide world texture needs twelve levels to reach 1x1.
    inline constexpr U32 kDirectNativeWorldTexMipCapacity = 12u;

    struct D3D12WorldTexUploadLayout
    {
        DXGI_FORMAT format = DXGI_FORMAT_R8G8B8A8_UNORM;
        U32 mipCount = 1u;
        U32 totalUploadBytes = 0u;
        U32 totalGpuBytes = 0u;
        std::array<D3D12WorldTexMipSubresourceInfo, kDirectNativeWorldTexMipCapacity> mips{};
    };

    struct EncodedWorldTexturePayload
    {
        U64 textureKey = 0u;
        U32 cappedSrcExtent = 0u;
        U32 targetW = 0u;
        U32 targetH = 0u;
        DXGI_FORMAT chosenFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
        U32 mipCount = 1u;
        U32 totalGpuBytes = 0u;
        bool hasAlphaMaskPixels = false;
        bool hasSemiTransparentPixels = false;
        bool isFullyTransparentTex = false;
        bool preservesLegacyEmissiveRgb = false;
        std::vector<std::uint8_t> encodedBytes;
    };

    struct WorldTextureSlotOwner
    {
        // A first-image offer can be admitted before it has a slot.
        U32 slot = kDirectNativeWorldTexSlotCount;
        U64 generation = 0u;
        bool restoreMip = false;
        U64 restoreSerial = 0u;
        bool operator==(const WorldTextureSlotOwner&) const noexcept = default;
    };

    struct WorldTexStagedMirrorInfo
    {
        U32 maxDim = 0u;
        U32 srcExtent = 0u;
        U16 width = 0u;
        U16 height = 0u;
        U16 warmFullW = 0u;
        U16 warmFullH = 0u;
        U16 format = 0u;
        bool stagedOrResident = false;
        bool fromWarmCache = false;
        bool isAlphaMask = false;
        bool hasSemiAlpha = false;
    };

    struct PendingWorldTexStagingItem
    {
        EncodedWorldTexturePayload payload;
        WorldTextureSlotOwner owner{};
        std::array<U8, 16> warmAssetUuid{};
        U32 warmFullW = 0u;
        U32 warmFullH = 0u;
        U64 enqueueEpoch = 0u;
        bool isWarmDiskCacheCommit = false;
        bool previewOnly = false;
    };

    struct DiskBcnUuidKey16
    {
        std::array<U8, 16> bytes{};
        bool operator==(const DiskBcnUuidKey16& o) const noexcept
        {
            return bytes == o.bytes;
        }
    };

    struct DiskBcnUuidKey16Hash
    {
        std::size_t operator()(const DiskBcnUuidKey16& k) const noexcept
        {
            U64 lo = 0u, hi = 0u;
            std::memcpy(&lo, k.bytes.data(), 8u);
            std::memcpy(&hi, k.bytes.data() + 8u, 8u);
            lo ^= hi + 0x9E3779B97F4A7C15ULL + (lo << 6u) + (lo >> 2u);
            return static_cast<std::size_t>(lo);
        }
    };

    inline constexpr U16 kFiredodoEffectiveBcnEncoderRevision =
        static_cast<U16>(kFiredodoDiskBcnCacheEncoderRevision + 1u);
    inline constexpr U8 kFiredodoBcnMetaFlagAlphaClassKnown = 0x08u;
    inline constexpr U8 kFiredodoBcnMetaFlagPreserveBc7Material = 0x10u;
    inline constexpr U8 kFiredodoBcnMetaFlagZeroAlphaRgbPreserved = 0x20u;

    #pragma pack(push, 1)
    struct D3D12BcnCacheHeader
    {
        U64 magic = 0x314E43424F444F46ULL; // "FODOBCN1"
        U16 version = 1u;
        U16 encoderRevision = kFiredodoEffectiveBcnEncoderRevision;
        U8  assetUuid[16]{};
        U16 dxgiFormat = 0u;
        U16 targetW = 0u;
        U16 targetH = 0u;
        U16 cappedSrcExtent = 0u;
        U16 fullWidth = 0u;
        U16 fullHeight = 0u;
        U8  mipCount = 0u;
        U8  metaFlags = 0u;
        U16 reserved0 = 0u;
        U32 unpaddedGpuBytes = 0u;
        U32 tightPayloadBytes = 0u;
        U32 reserved1 = 0u;
        U64 hash64 = 0u;
    };
    #pragma pack(pop)
    static_assert(sizeof(D3D12BcnCacheHeader) == 64u, "D3D12BcnCacheHeader must be exactly 64 bytes");

    inline bool isZeroAssetUuid16(const U8 uuidBytes[16]) noexcept
    {
        if (!uuidBytes) return true;
        U64 lo = 0u, hi = 0u;
        std::memcpy(&lo, uuidBytes, 8u);
        std::memcpy(&hi, uuidBytes + 8u, 8u);
        return (lo | hi) == 0u;
    }

    D3D12WorldTexUploadLayout computeD3D12WorldTexUploadLayout(
        U32 baseW,
        U32 baseH,
        DXGI_FORMAT format,
        U32 mipCount) noexcept;
    U32 worldTextureTargetDimension(U32 sourceDimension) noexcept;
    bool firedodoBcnCacheGpuBc7Enabled() noexcept;
    bool firedodoBcnCacheWantsBc7MaterialQuality(U64 key) noexcept;
    // R111 (Punkt 2): Prefer BC1 (4 bpp) over BC7 (8 bpp) for fully opaque world textures
    // while retaining BC7 for semi-transparent/alpha textures (same VRAM footprint as BC3).
    // A/B opt-out: FIREDODO_D3D12_OPAQUE_BC1=0 restores legacy opaque BC7.
    inline bool firedodoOpaqueBc1Preferred() noexcept
    {
        static const bool sEnabled = []() noexcept -> bool {
            const char* raw = std::getenv("FIREDODO_D3D12_OPAQUE_BC1");
            if (!raw || !*raw)
            {
                return true;
            }
            return !(raw[0] == '0' && raw[1] == '\0');
        }();
        return sEnabled;
    }
    U32 firedodoBcnCacheWorldBc5TrialSceneLimit() noexcept;
    bool firedodoBcnCacheWorldBc5TrialWantsNormal(U64 key) noexcept;
    U32 firedodoBcnCacheEnrollWorldTexRole(
        U64 key,
        bool normalOnly,
        U32 limit = 0xFFFFFFFFu,
        bool* outInserted = nullptr) noexcept;
    bool queryWorldTexStagedMirror(U64 textureKey, WorldTexStagedMirrorInfo& outInfo) noexcept;
    void storeWorldTexAssetMeta(
        U64 textureKey,
        const U8 assetUuidBytes[16],
        U16 fullWidth,
        U16 fullHeight,
        bool isImmutableGridAsset) noexcept;
    void recordDiskBcnWarmCommitInfo(
        const U8 assetUuidBytes[16],
        U32 fullW,
        U32 fullH,
        U32 loadedW,
        U32 loadedH,
        U32 dxgiFmt = 0u,
        bool hasAlphaMaskPixels = false,
        bool hasSemiAlpha = false) noexcept;
    bool queryDiskBcnWarmCommitInfoInternal(
        const U8 assetUuidBytes[16],
        U32* outFullW,
        U32* outFullH,
        U32* outLoadedW,
        U32* outLoadedH,
        std::uint8_t* outComponents = nullptr,
        bool* outIsAlphaMask = nullptr) noexcept;
    bool enqueuePendingWorldTexStaging(PendingWorldTexStagingItem&& item) noexcept;
    bool firedodoIsWorldTexStagingNearCapacity() noexcept;
    U64 firedodoLoadAsyncWorldTexGlobalEpoch() noexcept;

    class FiredodoD3D12DiskBcnCache
    {
    public:
        static constexpr U16 kCacheVersion = 1u;
        static constexpr U16 kEncoderRevision = kFiredodoEffectiveBcnEncoderRevision;
        static constexpr U64 kDefaultMaxCacheBytes = 16ULL * 1024ULL * 1024ULL * 1024ULL;

        struct TelemetrySnapshot
        {
            U64 hits = 0u;
            U64 misses = 0u;
            U64 warmCommits = 0u;
            U64 writes = 0u;
            U64 corruptRejected = 0u;
            U64 entryCount = 0u;
            U64 totalBytes = 0u;
            U64 warmSliced = 0u;
            U64 warmSliceSavedBytes = 0u;
            // Round 64 (ARCH C10 / Gap G10): Worker disk-read timing telemetry.
            U64 diskReads = 0u;
            U64 diskReadTotalUs = 0u;
            U64 diskReadMaxUs = 0u;
        };

        struct AsyncTightWriteJob
        {
            std::array<U8, 16> assetUuid{};
            DXGI_FORMAT chosenFormat = DXGI_FORMAT_UNKNOWN;
            U16 targetW = 0u;
            U16 targetH = 0u;
            U16 cappedSrcExtent = 0u;
            U16 fullWidth = 0u;
            U16 fullHeight = 0u;
            U8 mipCount = 0u;
            U8 metaFlags = 0u;
            U32 unpaddedGpuBytes = 0u;
            std::vector<U8> tightBytes;
        };

        static FiredodoD3D12DiskBcnCache& instance() noexcept;
        void syncMainThreadConfig(U32 fsDiskCacheSizeMb) noexcept;
        void primeMainThreadConfigIfUnset() noexcept;
        void notifyWarmStagedCommitted() noexcept;
        void invalidateWarmHold(U64 textureKey) noexcept;
        void satisfyWarmHoldOnCommit(
            U64 textureKey,
            U32 fullW,
            U32 fullH,
            U32 targetW,
            U32 targetH) noexcept;
        void shutdown() noexcept;
        void clearRuntimeHolds() noexcept;
        void setPressureMaxDim(U32 maxDim) noexcept;
        U32 pressureMaxDim() const noexcept;
        TelemetrySnapshot snapshotTelemetry() const noexcept;
        bool hasCachedCandidateOrShardPendingFast(
            const U8 assetUuidBytes[16],
            U32 exactW,
            U32 exactH,
            bool wantBc5Normal) noexcept;
        bool tryReadPayloadOnWorker(
            const U8 assetUuidBytes[16],
            U32 targetW,
            U32 targetH,
            bool wantBc5Normal,
            U64 textureKey,
            EncodedWorldTexturePayload& outPayload,
            U16* outFullW = nullptr,
            U16* outFullH = nullptr) noexcept;
        static bool packPayloadTightBuffer(
            const EncodedWorldTexturePayload& payload,
            std::vector<U8>& outTight,
            D3D12WorldTexUploadLayout& outLayout) noexcept;
        bool writePayloadAtomic(
            const U8 assetUuidBytes[16],
            U16 fullWidth,
            U16 fullHeight,
            const EncodedWorldTexturePayload& payload) noexcept;
        bool writeTightBytesAtomic(
            const U8 assetUuidBytes[16],
            DXGI_FORMAT chosenFormat,
            U16 targetW,
            U16 targetH,
            U16 cappedSrcExtent,
            U16 fullWidth,
            U16 fullHeight,
            U8 mipCount,
            U8 metaFlags,
            U32 unpaddedGpuBytes,
            const U8* tightData,
            std::size_t tightBytes) noexcept;
        bool enqueueTightWriteAsync(AsyncTightWriteJob&& job) noexcept;
        bool enqueuePayloadWriteAsync(
            const U8 assetUuidBytes[16],
            U16 fullWidth,
            U16 fullHeight,
            const EncodedWorldTexturePayload& payload) noexcept;
        bool requestWarmLoad(
            const U8 assetUuidBytes[16],
            U64 textureKey,
            LLViewerFetchedTexture* ownerTex,
            S32 requestedGoalDim,
            bool wantBc5Normal) noexcept;
        bool shouldHoldFetch(
            U64 textureKey,
            S32 desiredDiscard,
            S32 fullWidth,
            S32 fullHeight) noexcept;
    };
} // namespace firedodo_d3d12_cutover
