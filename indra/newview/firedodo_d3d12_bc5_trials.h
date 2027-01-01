// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <array>
#include <atomic>
#include <cstdint>

class LLImageRaw;

namespace firedodo_d3d12_bc5
{
inline constexpr std::uint32_t kSceneLimit = 16u;
inline constexpr std::uint32_t kScene32Limit = 32u;
inline constexpr std::uint32_t kScene64Limit = 64u;
inline constexpr std::uint32_t kScene256Limit = 256u;
inline constexpr std::uint32_t kTableSize = 2u * kScene256Limit;

enum class RawRole { Unknown, NormalOnly, FullChannels };

constexpr RawRole classifyFaceUse(int normalFaces, int totalFaces, bool usedByVolume) noexcept
{
    if (usedByVolume || totalFaces > normalFaces) return RawRole::FullChannels;
    return normalFaces > 0 && normalFaces == totalFaces ? RawRole::NormalOnly : RawRole::Unknown;
}

constexpr bool canNominateRaw(RawRole role, bool allowNewSlotAllocation, std::uint32_t width,
    std::uint32_t height, std::uint32_t components, bool isAlphaOnlyFormat) noexcept
{
    return role == RawRole::NormalOnly && !allowNewSlotAllocation && components == 3u && !isAlphaOnlyFormat &&
        width >= 64u && height >= 64u && (width >= 512u || height >= 512u) &&
        (width & 3u) == 0u && (height & 3u) == 0u;
}

// Writers hold the cutover mutex. Encoders can read published roles without it.
// Keep entries for the process lifetime so slot eviction cannot reset a color veto.
class Trials
{
public:
    std::uint32_t find(std::uint64_t key) const noexcept
    {
        if (key == 0u || mCount.load(std::memory_order_acquire) == 0u) return kTableSize;
        return probe(key, false);
    }

    std::uint32_t add(std::uint64_t key, bool normal, std::uint32_t limit) noexcept
    {
        if (key == 0u || count() >= limit) return kTableSize;
        const auto index = probe(key, true);
        if (index == kTableSize || mEntries[index].key.load(std::memory_order_relaxed) != 0u) return kTableSize;
        auto& entry = mEntries[index];
        entry.normal.store(normal, std::memory_order_relaxed);
        entry.key.store(key, std::memory_order_release);
        mCount.fetch_add(1u, std::memory_order_release);
        return index;
    }

    bool wantsNormal(std::uint64_t key) const noexcept
    {
        const auto index = find(key);
        return index != kTableSize && mEntries[index].normal.load(std::memory_order_acquire);
    }

    bool requireFull(std::uint32_t index) noexcept
    {
        return index < kTableSize && mEntries[index].normal.exchange(false, std::memory_order_acq_rel);
    }

    std::uint32_t count() const noexcept { return mCount.load(std::memory_order_acquire); }

private:
    std::uint32_t probe(std::uint64_t key, bool includeEmpty) const noexcept
    {
        auto index = static_cast<std::uint32_t>(key % kTableSize);
        for (std::uint32_t step = 0u; step < kTableSize; ++step)
        {
            const auto stored = mEntries[index].key.load(std::memory_order_acquire);
            if (stored == key) return index;
            if (stored == 0u) return includeEmpty ? index : kTableSize;
            index = (index + 1u) % kTableSize;
        }
        return kTableSize;
    }

    struct Entry
    {
        std::atomic<std::uint64_t> key{0u};
        std::atomic<bool> normal{false};
    };
    std::array<Entry, kTableSize> mEntries{};
    std::atomic<std::uint32_t> mCount{0u};
};
}

class LLViewerTexture;

bool firedodoWorldBc5TrialUsesEarlyRawRoles() noexcept;
bool firedodoWorldBc5RawCensusEnabled() noexcept;
firedodo_d3d12_bc5::RawRole firedodoClassifyWorldBc5FaceUse(const LLViewerTexture& tex) noexcept;
void firedodoRememberWorldBc5TrialTexture(std::uint32_t trial, LLViewerTexture* tex);

bool firedodoNotifyWorldTextureRawCreated(
    std::uint64_t textureKey,
    std::uint32_t width,
    std::uint32_t height,
    const std::uint8_t* rawPixels,
    std::uint32_t srcComponents,
    bool isAlphaOnlyFormat,
    bool allowNewSlotAllocation,
    firedodo_d3d12_bc5::RawRole role,
    std::uint32_t& earlyTrial,
    bool observeBc5Raw = false,
    LLImageRaw* decoded = nullptr) noexcept; // the owner of rawPixels: read by a worker, so that nothing is copied here
