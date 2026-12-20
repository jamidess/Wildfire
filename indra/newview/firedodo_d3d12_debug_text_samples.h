// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_d3d12_debug_text_atlas.h"

namespace firedodo_d3d12_debug_text
{
    struct AtlasSample
    {
        std::size_t pageIndex = 0u;
        std::array<float, 2> uv{};
        std::array<std::uint8_t, 4> rgba{};
    };

    struct AtlasSamplePlan
    {
        std::array<AtlasSample, 2u * kMaxAtlasPages> samples{};
        std::size_t count = 0u;
        std::size_t pointPages = 0u;
        std::size_t wrapPages = 0u;
    };

    inline bool atlasSampleContrast(const std::uint8_t* left, const std::uint8_t* right) noexcept
    {
        constexpr int minimumDelta = 8;
        if (std::abs(int(left[3]) - int(right[3])) >= minimumDelta) return true;
        if (left[3] == 0u || right[3] == 0u) return false;
        for (std::size_t channel = 0u; channel < 3u; ++channel)
        {
            if (std::abs(int(left[channel]) - int(right[channel])) >= minimumDelta) return true;
        }
        return false;
    }

    inline AtlasSamplePlan chooseAtlasSamples(std::span<const firedodo_native::SkyTextureSnapshot> pages) noexcept
    {
        AtlasSamplePlan plan;
        if (pages.size() > kMaxAtlasPages) return plan;

        for (std::size_t pageIndex = 0u; pageIndex < pages.size(); ++pageIndex)
        {
            const auto& page = pages[pageIndex];
            if (page.format != firedodo_native::SkyTextureFormat::LinearRGBA8 || page.mips.size() != 1u ||
                page.mips.front().width > kMaxAtlasDimension || page.mips.front().height > kMaxAtlasDimension ||
                page.validate() != firedodo_native::SkyTextureCheck::Ready)
            {
                return {};
            }

            const auto& mip = page.mips.front();
            const float invWidth = 1.f / static_cast<float>(mip.width);
            const float invHeight = 1.f / static_cast<float>(mip.height);
            auto texel = [&](std::uint32_t x, std::uint32_t y) {
                return mip.bytes.data() + (static_cast<std::size_t>(y) * mip.width + x) * 4u;
            };
            auto add = [&](float u, float v, const std::uint8_t* rgba) {
                plan.samples[plan.count++] = {pageIndex, {u, v}, {rgba[0], rgba[1], rgba[2], rgba[3]}};
            };
            bool point = false;
            bool wrap = false;
            for (std::uint32_t y = 0u; y < mip.height && !(point && wrap); ++y)
            {
                for (std::uint32_t x = 0u; x < mip.width && !(point && wrap); ++x)
                {
                    const auto* rgba = texel(x, y);
                    const float u = (static_cast<float>(x) + 0.5f) * invWidth;
                    const float v = (static_cast<float>(y) + 0.5f) * invHeight;
                    if (!point)
                    {
                        // Move a quarter texel toward a different neighbor without leaving this texel.
                        if (x + 1u < mip.width && atlasSampleContrast(rgba, texel(x + 1u, y)))
                        {
                            add(u + 0.25f * invWidth, v, rgba);
                            point = true;
                        }
                        else if (y + 1u < mip.height && atlasSampleContrast(rgba, texel(x, y + 1u)))
                        {
                            add(u, v + 0.25f * invHeight, rgba);
                            point = true;
                        }
                    }
                    if (!wrap)
                    {
                        // A full UV period preserves this texel with wrap but clamps to an edge.
                        if (atlasSampleContrast(rgba, texel(mip.width - 1u, y)))
                        {
                            add(u + 1.f, v, rgba);
                            wrap = true;
                        }
                        else if (atlasSampleContrast(rgba, texel(x, mip.height - 1u)))
                        {
                            add(u, v + 1.f, rgba);
                            wrap = true;
                        }
                    }
                }
            }
            plan.pointPages += point ? 1u : 0u;
            plan.wrapPages += wrap ? 1u : 0u;
        }
        return plan;
    }
}
