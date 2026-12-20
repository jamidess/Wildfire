// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_world_tex_encoder_internal.h
 * @brief CPU BCn / RGBA World Texture Upload Layout, Census, and Payload Encoder (M3b).
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_bcn_disk_cache_internal.h"
#include "firedodo_d3d12_nextgen_state_internal.h"
#include "firedodo_d3d12_bc5_trials.h"

#include <algorithm>
#include <array>
#include <cstdint>

bool firedodoWorldBc5RawCensusEnabled() noexcept;

namespace firedodo_d3d12_cutover
{
    bool worldBc3AlphaEndpointsTrialEnabled() noexcept;

    bool makeWorldTextureMipTailDesc(
        const D3D12_RESOURCE_DESC& source,
        U32 submittedExtent,
        D3D12_RESOURCE_DESC& outDesc) noexcept;

    // Round 40: losslessly drops top mip level(s) from an already-encoded BCn/RGBA8 payload so
    // max(targetW, targetH) <= maxExtent without re-encoding. Returns dropped mip count (0 = unchanged).
    U32 sliceEncodedWorldTexturePayloadTopMips(
        EncodedWorldTexturePayload& payload,
        U32 maxExtent) noexcept;

    // The cutover mutex guards this opt-in scratch table. No pixels or viewer objects are kept.
    class WorldBc5RawCensus
    {
    public:
        static constexpr U32 maxKeys = 4096u;

        struct Entry
        {
            U64 key = 0u;
            U32 offeredSavingsBytes = 0u;
            U32 admittedSavingsBytes = 0u;
            bool seenNormal = false;
            bool seenFullChannels = false;
        };

        struct Summary
        {
            U32 unique = 0u;
            U32 unknown = 0u;
            U32 fullChannels = 0u;
            U32 vetoedEligible = 0u;
            U32 normalIneligible = 0u;
            U32 eligible = 0u;
            U32 admitted = 0u;
            U64 offeredSavingsBytes = 0u;
            U64 admittedSavingsBytes = 0u;
            U64 saturatedOffers = 0u;
        };

        Entry* observe(U64 key, firedodo_d3d12_bc5::RawRole role, U32 savingsBytes) noexcept
        {
            using firedodo_d3d12_bc5::RawRole;
            constexpr U32 indexBits = 13u;
            static_assert(2u * maxKeys == (1u << indexBits));
            U32 index = static_cast<U32>((key * 11400714819323198485ull) >> (64u - indexBits));
            for (;;)
            {
                auto& entry = mEntries[index];
                if (entry.key == key || entry.key == 0u)
                {
                    if (entry.key == 0u)
                    {
                        if (mUnique == maxKeys)
                        {
                            ++mSaturatedOffers;
                            return nullptr;
                        }
                        entry.key = key;
                        ++mUnique;
                    }
                    entry.seenNormal |= role == RawRole::NormalOnly;
                    entry.seenFullChannels |= role == RawRole::FullChannels;
                    entry.offeredSavingsBytes = std::max(entry.offeredSavingsBytes, savingsBytes);
                    return &entry;
                }
                index = (index + 1u) & ((1u << indexBits) - 1u);
            }
        }

        Summary take() noexcept
        {
            Summary summary;
            summary.unique = mUnique;
            summary.saturatedOffers = mSaturatedOffers;
            for (auto& entry : mEntries)
            {
                if (entry.key == 0u) continue;
                if (entry.seenFullChannels)
                {
                    ++summary.fullChannels;
                    summary.vetoedEligible += entry.offeredSavingsBytes != 0u;
                }
                else if (entry.offeredSavingsBytes != 0u)
                {
                    ++summary.eligible;
                    summary.admitted += entry.admittedSavingsBytes != 0u;
                    summary.offeredSavingsBytes += entry.offeredSavingsBytes;
                    summary.admittedSavingsBytes += entry.admittedSavingsBytes;
                }
                else if (entry.seenNormal) ++summary.normalIneligible;
                else ++summary.unknown;
                entry = {};
            }
            mUnique = 0u;
            mSaturatedOffers = 0u;
            return summary;
        }

    private:
        std::array<Entry, 2u * maxKeys> mEntries{};
        U32 mUnique = 0u;
        U64 mSaturatedOffers = 0u;
    };

    WorldBc5RawCensus& worldBc5RawCensusLocked() noexcept;
    U32 estimateWorldBc5RawSavingsBytes(U32 width, U32 height) noexcept;
    void logWorldBc5RawCensusLocked(U64 frame) noexcept;

    bool encodeDirectNativeWorldTexturePayload(
        U64 textureKey,
        U32 srcWidth,
        U32 srcHeight,
        const std::uint8_t* srcRgbaPixels,
        bool flipY,
        U32 srcComponents,
        bool isAlphaOnlyFormat,
        EncodedWorldTexturePayload& outPayload,
        bool previewOnly = false) noexcept;
} // namespace firedodo_d3d12_cutover
