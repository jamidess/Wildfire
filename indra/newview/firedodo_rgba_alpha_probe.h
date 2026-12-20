// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <cstddef>
#include <cstdint>

#if defined(_M_X64) || defined(__SSE2__)
#include <emmintrin.h>
#endif

namespace firedodo_texture
{
inline bool rgbaAlphaIsOpaqueForCompression(const std::uint8_t* pixels, std::size_t pixelCount) noexcept
{
    // BCn admission considers alpha 252 to 255 opaque. RGB bytes don't participate.
    constexpr unsigned opaqueBits = 0xfcu;
#if defined(_M_X64) || defined(__SSE2__)
    const auto alphaMask = _mm_set1_epi32(-0x04000000); // 0xfc000000 for little-endian RGBA.
    while (pixelCount >= 16u)
    {
        const auto a = _mm_loadu_si128(reinterpret_cast<const __m128i*>(pixels));
        const auto b = _mm_loadu_si128(reinterpret_cast<const __m128i*>(pixels + 16u));
        const auto c = _mm_loadu_si128(reinterpret_cast<const __m128i*>(pixels + 32u));
        const auto d = _mm_loadu_si128(reinterpret_cast<const __m128i*>(pixels + 48u));
        const auto combined = _mm_and_si128(_mm_and_si128(a, b), _mm_and_si128(c, d));
        const auto opaque = _mm_cmpeq_epi32(_mm_and_si128(combined, alphaMask), alphaMask);
        if (_mm_movemask_epi8(opaque) != 0xffff)
        {
            return false;
        }
        pixels += 64u;
        pixelCount -= 16u;
    }
#endif
    while (pixelCount >= 8u)
    {
        const unsigned alphaBits = pixels[3] & pixels[7] & pixels[11] & pixels[15] &
            pixels[19] & pixels[23] & pixels[27] & pixels[31];
        if ((alphaBits & opaqueBits) != opaqueBits)
        {
            return false;
        }
        pixels += 32u;
        pixelCount -= 8u;
    }
    while (pixelCount != 0u)
    {
        if (pixels[3] < opaqueBits)
        {
            return false;
        }
        pixels += 4u;
        --pixelCount;
    }
    return true;
}
}
