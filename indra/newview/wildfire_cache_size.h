// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file wildfire_cache_size.h
 * @brief One size for everything the viewer keeps on the disk.
 *
 * There used to be three: for downloaded pictures, for pictures made ready for the graphics card, and for everything
 * else. Nobody could know what to set them to. Now there is one, which is chosen by itself the first time, and the
 * viewer divides it.
 *
 * All sizes are whole GB. No viewer code in here, so that test_wildfire_one_cache_size.py can run it.
 */

#pragma once

#include <algorithm>
#include <cstdint>

namespace wildfire_cache_size
{
    inline constexpr const char* kSetting = "WildfireCacheSizeGB"; // 0 until it has been chosen
    inline constexpr std::uint64_t kOneGb = 1024ull * 1024ull * 1024ull;
    inline constexpr std::uint32_t kLeast = 4u;
    inline constexpr std::uint32_t kUsual = 20u;
    inline constexpr std::uint32_t kMost = 200u;

    // Meshes, sounds and animations get a third. A place needs about that much of them next to its pictures.
    constexpr std::uint32_t forTheRest(std::uint32_t gb) noexcept { return std::max(gb / 3u, 1u); }
    constexpr std::uint32_t forPictures(std::uint32_t gb) noexcept { return std::max(gb, 2u) - forTheRest(gb); }

    // The three sizes from before, as they are in the settings.
    struct Before
    {
        std::uint32_t downloadedMb = 0u;
        std::uint32_t readyMadeGb = 0u; // 0 while it had not been chosen
        std::uint32_t restMb = 0u;
    };

    // A tenth of what is free, so that a small drive is not filled up. Whoever had made one of the three larger than it
    // was from the start keeps as much as they had altogether.
    constexpr std::uint32_t first(std::uint64_t freeBytes, const Before& before) noexcept
    {
        constexpr std::uint32_t kDownloadedMbFromTheStart = 2048u;
        constexpr std::uint32_t kReadyMadeGbFromTheStart = 16u;
        constexpr std::uint32_t kRestMbFromTheStart = 2048u;
        const std::uint32_t byItself =
            static_cast<std::uint32_t>(std::clamp<std::uint64_t>(freeBytes / (10u * kOneGb), kLeast, kUsual));
        if (before.downloadedMb <= kDownloadedMbFromTheStart && before.readyMadeGb <= kReadyMadeGbFromTheStart &&
            before.restMb <= kRestMbFromTheStart)
        {
            return byItself;
        }
        const std::uint64_t altogether =
            (std::uint64_t{before.downloadedMb} + before.restMb + 1023u) / 1024u + before.readyMadeGb;
        return static_cast<std::uint32_t>(std::clamp<std::uint64_t>(altogether, byItself, kMost));
    }
}
