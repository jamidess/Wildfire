// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Portable backend capability metadata. Registration and a Supported result are
// not completion evidence, ownership, resource admission or permission to draw.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>

namespace firedodo_render
{
enum class BackendKind : std::uint8_t { OpenGL, D3D12 };

struct BackendKey
{
    std::uint64_t identity = 0;
    std::uint64_t deviceEpoch = 0;
    BackendKind kind = BackendKind::OpenGL;

    bool valid() const noexcept
    {
        constexpr auto invalid = std::numeric_limits<std::uint64_t>::max();
        return identity && identity != invalid && deviceEpoch && deviceEpoch != invalid &&
            static_cast<unsigned>(kind) <= static_cast<unsigned>(BackendKind::D3D12);
    }
    bool operator==(const BackendKey& other) const noexcept
    {
        return identity == other.identity && deviceEpoch == other.deviceEpoch && kind == other.kind;
    }
    bool operator!=(const BackendKey& other) const noexcept { return !(*this == other); }
};

using FeatureMask = std::uint32_t;
enum Feature : FeatureMask
{
    AsyncTextureUpload = 1u << 0,
    AsyncGeometryUpload = 1u << 1,
    CompleteCpuMipChain = 1u << 2,
    GpuMipGeneration = 1u << 3,
    NativeScene = 1u << 4,
    NativePresent = 1u << 5
};
inline constexpr FeatureMask knownFeatures = AsyncTextureUpload | AsyncGeometryUpload |
    CompleteCpuMipChain | GpuMipGeneration | NativeScene | NativePresent;

enum class TextureFormat : std::uint8_t { RGBA8Linear, RGBA8Srgb, RGBA32Float };
inline constexpr std::size_t textureFormatCount = 3;

using FormatUsageMask = std::uint32_t;
enum FormatUsage : FormatUsageMask
{
    CopyDestination = 1u << 0,
    ShaderSample = 1u << 1,
    RenderTarget = 1u << 2
};
inline constexpr FormatUsageMask knownFormatUsages = CopyDestination | ShaderSample | RenderTarget;

inline std::uint32_t fullMipLevelCount(std::uint32_t width, std::uint32_t height) noexcept
{
    std::uint32_t maximum = width > height ? width : height;
    std::uint32_t levels = 0;
    while (maximum)
    {
        ++levels;
        maximum >>= 1;
    }
    return levels;
}

struct BackendLimits
{
    std::uint32_t maxTextureExtent = 0;
    std::uint32_t maxMipLevels = 0;
    std::uint64_t maxUploadBytes = 0;

    bool valid() const noexcept
    {
        return maxTextureExtent && maxTextureExtent != std::numeric_limits<std::uint32_t>::max() &&
            maxMipLevels && maxMipLevels <= fullMipLevelCount(maxTextureExtent, maxTextureExtent) &&
            maxUploadBytes && maxUploadBytes != std::numeric_limits<std::uint64_t>::max();
    }
};

struct BackendCapabilities
{
    FeatureMask features = 0;
    // Indexed by TextureFormat. Zero means this format has no advertised usage.
    std::array<FormatUsageMask, textureFormatCount> formatUsage{};
    BackendLimits limits{};

    bool valid() const noexcept
    {
        if ((features & ~knownFeatures) || !limits.valid()) return false;
        for (const auto usage : formatUsage)
            if (usage & ~knownFormatUsages) return false;
        return true;
    }
};

struct BackendRecord
{
    BackendKey key{};
    BackendCapabilities capabilities{};
    bool valid() const noexcept { return key.valid() && capabilities.valid(); }
};

struct TextureRequest
{
    TextureFormat format = TextureFormat::RGBA8Linear;
    FormatUsageMask usage = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t mipLevels = 0;

    bool valid() const noexcept
    {
        return static_cast<std::size_t>(format) < textureFormatCount &&
            usage && !(usage & ~knownFormatUsages) &&
            width && width != std::numeric_limits<std::uint32_t>::max() &&
            height && height != std::numeric_limits<std::uint32_t>::max() &&
            mipLevels && mipLevels <= fullMipLevelCount(width, height);
    }
};

struct CapabilityRequest
{
    FeatureMask requiredFeatures = 0;
    std::uint64_t uploadBytes = 0;
    std::optional<TextureRequest> texture;

    bool valid() const noexcept
    {
        return (requiredFeatures || texture.has_value()) && !(requiredFeatures & ~knownFeatures) &&
            uploadBytes != std::numeric_limits<std::uint64_t>::max() &&
            (!texture || texture->valid());
    }
};

enum class QueryResult
{
    Supported, NotRegistered, StaleEpoch, UnsupportedFeature,
    UnsupportedFormat, LimitExceeded, InvalidRequest
};

enum class RegistryCheck
{
    Ready, InvalidArgument, Duplicate, ReplacementRequiresUnregister,
    CapacityExceeded, NotRegistered, StaleEpoch
};

class BackendRegistry
{
public:
    static constexpr std::size_t capacity = 2;
    std::size_t size() const noexcept { return mSize; }

    // Identity denotes one concrete backend owner. Registration copies the
    // metadata; changing kind, epoch or capabilities requires exact unregister.
    RegistryCheck registerBackend(const BackendRecord& record) noexcept
    {
        if (!record.valid()) return RegistryCheck::InvalidArgument;
        for (std::size_t i = 0; i < mSize; ++i)
        {
            if (mRecords[i].key == record.key) return RegistryCheck::Duplicate;
            if (mRecords[i].key.identity == record.key.identity)
                return RegistryCheck::ReplacementRequiresUnregister;
        }
        if (mSize == capacity) return RegistryCheck::CapacityExceeded;
        mRecords[mSize++] = record;
        return RegistryCheck::Ready;
    }

    RegistryCheck unregisterBackend(BackendKey key) noexcept
    {
        if (!key.valid()) return RegistryCheck::InvalidArgument;
        for (std::size_t i = 0; i < mSize; ++i)
        {
            if (mRecords[i].key == key)
            {
                for (std::size_t j = i + 1; j < mSize; ++j) mRecords[j - 1] = mRecords[j];
                mRecords[--mSize] = {};
                return RegistryCheck::Ready;
            }
            if (sameOwnerKind(mRecords[i].key, key)) return RegistryCheck::StaleEpoch;
        }
        return RegistryCheck::NotRegistered;
    }

    QueryResult query(BackendKey key, const CapabilityRequest& request) const noexcept
    {
        if (!key.valid() || !request.valid()) return QueryResult::InvalidRequest;
        const BackendRecord* record = nullptr;
        for (std::size_t i = 0; i < mSize; ++i)
        {
            if (mRecords[i].key == key)
            {
                record = &mRecords[i];
                break;
            }
            if (sameOwnerKind(mRecords[i].key, key)) return QueryResult::StaleEpoch;
        }
        if (!record) return QueryResult::NotRegistered;
        const auto& capabilities = record->capabilities;
        if ((capabilities.features & request.requiredFeatures) != request.requiredFeatures)
            return QueryResult::UnsupportedFeature;
        if (request.texture)
        {
            const auto& texture = *request.texture;
            const auto supported = capabilities.formatUsage[static_cast<std::size_t>(texture.format)];
            if ((supported & texture.usage) != texture.usage) return QueryResult::UnsupportedFormat;
            if (texture.width > capabilities.limits.maxTextureExtent ||
                texture.height > capabilities.limits.maxTextureExtent ||
                texture.mipLevels > capabilities.limits.maxMipLevels)
                return QueryResult::LimitExceeded;
        }
        if (request.uploadBytes > capabilities.limits.maxUploadBytes) return QueryResult::LimitExceeded;
        return QueryResult::Supported;
    }

private:
    static bool sameOwnerKind(BackendKey left, BackendKey right) noexcept
    {
        return left.identity == right.identity && left.kind == right.kind;
    }
    std::array<BackendRecord, capacity> mRecords{};
    std::size_t mSize = 0;
};
}
