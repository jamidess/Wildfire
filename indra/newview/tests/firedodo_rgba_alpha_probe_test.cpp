// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_rgba_alpha_probe.h"

#include <array>
#include <cstdio>

namespace
{
bool scalarOpaque(const std::uint8_t* pixels, std::size_t count)
{
    for (std::size_t pixel = 0; pixel < count; ++pixel)
        if (pixels[pixel * 4u + 3u] < 252u) return false;
    return true;
}

bool matches(const std::uint8_t* pixels, std::size_t count, std::size_t offset)
{
    if (firedodo_texture::rgbaAlphaIsOpaqueForCompression(pixels, count) == scalarOpaque(pixels, count))
        return true;
    std::fprintf(stderr, "RGBA opacity probe changed at pixel count %zu, byte offset %zu\n", count, offset);
    return false;
}
}

int main()
{
    constexpr std::size_t longest = 49u;
    std::array<std::uint8_t, 32u + longest * 4u + 32u> bytes{};
    for (std::size_t offset = 0; offset < 32u; ++offset)
    {
        auto* pixels = bytes.data() + offset;
        for (std::size_t count = 0; count <= longest; ++count)
        {
            bytes.fill(0u); // Zero-alpha outside the input must have no effect.
            for (std::size_t pixel = 0; pixel < count; ++pixel)
            {
                pixels[pixel * 4u] = static_cast<std::uint8_t>(pixel * 11u);
                pixels[pixel * 4u + 1u] = static_cast<std::uint8_t>(pixel * 13u);
                pixels[pixel * 4u + 2u] = static_cast<std::uint8_t>(pixel * 17u);
                pixels[pixel * 4u + 3u] = static_cast<std::uint8_t>(252u + (pixel % 4u));
            }
            if (!matches(pixels, count, offset)) return 1;
            for (std::size_t pixel = 0; pixel < count; ++pixel)
            {
                auto& alpha = pixels[pixel * 4u + 3u];
                const auto original = alpha;
                // Cover every alpha value in every SIMD lane and scalar tail.
                for (unsigned value = 0; value <= 255u; ++value)
                {
                    alpha = static_cast<std::uint8_t>(value);
                    if (!matches(pixels, count, offset)) return 1;
                }
                alpha = original;
            }
        }
    }
    std::puts("Packed RGBA opacity matches scalar thresholds at every tested alignment and tail.");
    return 0;
}
