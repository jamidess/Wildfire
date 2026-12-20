// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Portable output topology for the opt-in linear-float texture producer.
// This metadata limit does not enlarge the COPY source's existing input limits.
#pragma once
#include <array>
#include <cstdint>
#include <limits>

namespace firedodo_native
{
enum class NativeTextureMipMode : unsigned { SingleLevel = 1, FullChainAreaBox = 2 };

inline bool validNativeTextureMipMode(NativeTextureMipMode mode) noexcept
{
    return mode == NativeTextureMipMode::SingleLevel || mode == NativeTextureMipMode::FullChainAreaBox;
}

struct NativeTextureMipExtent
{
    std::uint32_t width = 0, height = 0;
};

struct NativeTextureMipLayout
{
    static constexpr std::uint32_t maxExtent = 16384, maxLevels = 15;
    std::array<NativeTextureMipExtent, maxLevels> levels{};
    std::uint32_t count = 0;
    std::uint64_t logicalBytes = 0;
};

// Every output texel is four float32 channels. Sum each level exactly: a
// skinny 1xN chain can approach twice its base size, rather than four thirds.
inline bool makeNativeTextureMipLayout(std::uint32_t width, std::uint32_t height,
    NativeTextureMipMode mode, NativeTextureMipLayout& output) noexcept
{
    output = {};
    if (!width || !height || width > NativeTextureMipLayout::maxExtent ||
        height > NativeTextureMipLayout::maxExtent || !validNativeTextureMipMode(mode)) return false;
    NativeTextureMipLayout candidate;
    for (;;)
    {
        if (candidate.count >= NativeTextureMipLayout::maxLevels) return false;
        const std::uint64_t bytes = std::uint64_t(width) * height * 16;
        if (bytes > (std::numeric_limits<std::uint64_t>::max)() - candidate.logicalBytes) return false;
        candidate.levels[candidate.count++] = {width, height};
        candidate.logicalBytes += bytes;
        if (mode == NativeTextureMipMode::SingleLevel || (width == 1 && height == 1)) break;
        width = width > 1 ? width / 2 : 1;
        height = height > 1 ? height / 2 : 1;
    }
    output = candidate;
    return true;
}
}
