// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_sky_texture.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <span>

namespace firedodo_d3d12_debug_text
{
    inline constexpr std::size_t kMaxAtlasPages = 4u;
    inline constexpr std::uint32_t kMaxAtlasDimension = 512u;
    using AtlasPages = std::vector<firedodo_native::SkyTextureSnapshot>;

    inline std::optional<firedodo_native::SkyTextureSnapshot> copyAtlasPage(
        std::uint32_t width, std::uint32_t height, std::uint32_t components,
        std::span<const std::uint8_t> source, std::size_t pageIndex, std::uint64_t revision)
    {
        if (width == 0u || width > kMaxAtlasDimension || height == 0u || height > kMaxAtlasDimension ||
            (components != 2u && components != 4u) || pageIndex >= kMaxAtlasPages || revision == 0u)
        {
            return std::nullopt;
        }

        const std::size_t pixelCount = static_cast<std::size_t>(width) * height;
        if (source.size() != pixelCount * components) return std::nullopt;

        firedodo_native::SkyTextureSnapshot page;
        // The uploader needs a nonzero identity. Page indices are local to this packet.
        page.resource = pageIndex + 1u;
        page.revision = revision;
        page.u = page.v = firedodo_native::SkyTextureWrap::Repeat;
        page.filter = firedodo_native::SkyTextureFilter::Point;
        page.lastMip = 0u;

        auto& mip = page.mips.emplace_back();
        mip.width = width;
        mip.height = height;
        if (components == 4u)
        {
            mip.bytes.assign(source.begin(), source.end());
        }
        else
        {
            mip.bytes.resize(pixelCount * 4u);
            auto* rgba = mip.bytes.data();
            for (std::size_t pixel = 0u; pixel < pixelCount; ++pixel)
            {
                const auto luminance = source[pixel * 2u];
                rgba[pixel * 4u] = luminance;
                rgba[pixel * 4u + 1u] = luminance;
                rgba[pixel * 4u + 2u] = luminance;
                rgba[pixel * 4u + 3u] = source[pixel * 2u + 1u];
            }
        }
        return page;
    }

    bool stageAtlasPages(AtlasPages&& pages) noexcept;

    inline bool terminalLineEnabled() noexcept
    {
        static const bool enabled = [] {
            const char* value = std::getenv("FIREDODO_D3D12_DEBUG_TEXT_TERMINAL");
            return value && std::strcmp(value, "1") == 0;
        }();
        return enabled;
    }

    inline bool fullOverlayEnabled() noexcept
    {
        static const bool enabled = [] {
            const char* value = std::getenv("FIREDODO_D3D12_DEBUG_TEXT_FULL");
            return value && value[0] == '1' && value[1] == '\0';
        }();
        return enabled;
    }

    inline bool deferredOverlayEnabled() noexcept { return fullOverlayEnabled() || terminalLineEnabled(); }

    inline constexpr std::size_t kMaxTerminalLineVertices = 768u;
    inline constexpr std::size_t kMaxFullOverlayVertices = 8192u;
    inline constexpr std::size_t kMaxFullOverlayRuns = 256u;
    inline constexpr std::size_t kMaxFullOverlayLines = 128u;
    inline constexpr std::uint32_t kBackdropPage = static_cast<std::uint32_t>(kMaxAtlasPages);
    struct TerminalVertex
    {
        std::array<float, 2> position;
        std::array<float, 2> uv;
        std::array<std::uint8_t, 4> color;
    };
    static_assert(sizeof(TerminalVertex) == 20u && offsetof(TerminalVertex, color) == 16u);

    struct FullOverlayRun
    {
        std::uint32_t first, count, page;
    };

    inline bool validFullOverlay(std::span<const firedodo_native::SkyTextureSnapshot> pages,
        std::span<const TerminalVertex> vertices, std::span<const FullOverlayRun> runs) noexcept
    {
        if (pages.size() > kMaxAtlasPages || vertices.empty() || vertices.size() > kMaxFullOverlayVertices ||
            runs.empty() || runs.size() > kMaxFullOverlayRuns) return false;
        for (const auto& page : pages)
            if (page.format != firedodo_native::SkyTextureFormat::LinearRGBA8 || page.mips.size() != 1u ||
                page.mips[0].width > kMaxAtlasDimension || page.mips[0].height > kMaxAtlasDimension ||
                page.filter != firedodo_native::SkyTextureFilter::Point ||
                page.u != firedodo_native::SkyTextureWrap::Repeat || page.v != firedodo_native::SkyTextureWrap::Repeat ||
                page.validate() != firedodo_native::SkyTextureCheck::Ready) return false;
        for (const auto& vertex : vertices)
            if (!std::isfinite(vertex.position[0]) || !std::isfinite(vertex.position[1]) ||
                !std::isfinite(vertex.uv[0]) || !std::isfinite(vertex.uv[1])) return false;
        std::size_t first = 0u;
        for (const auto& run : runs)
        {
            if (run.first != first || !run.count || run.count % 3u || run.count > vertices.size() - first ||
                (run.page != kBackdropPage && run.page >= pages.size())) return false;
            first += run.count;
        }
        return first == vertices.size();
    }

    inline void appendFullBackdrop(std::vector<TerminalVertex>& vertices, std::vector<FullOverlayRun>& runs,
        float left, float top, float right, float bottom, const std::array<float, 4>& tint)
    {
        std::array<std::uint8_t, 4> rgba;
        for (std::size_t i = 0u; i < rgba.size(); ++i)
            rgba[i] = static_cast<std::uint8_t>(std::clamp(tint[i], 0.f, 1.f) * 255.f);
        const TerminalVertex tl{{left, top}, {}, rgba}, bl{{left, bottom}, {}, rgba};
        const TerminalVertex br{{right, bottom}, {}, rgba}, tr{{right, top}, {}, rgba};
        runs.push_back({static_cast<std::uint32_t>(vertices.size()), 6u, kBackdropPage});
        vertices.insert(vertices.end(), {tl, bl, br, tl, br, tr});
    }

    bool canRestoreTerminalLineInterop() noexcept;
    bool claimFullOverlay(std::span<const firedodo_native::SkyTextureSnapshot> pages,
        std::span<const TerminalVertex> vertices, std::span<const FullOverlayRun> runs,
        std::uint32_t width, std::uint32_t height, std::uint32_t lines) noexcept;
    bool claimTerminalLine(const firedodo_native::SkyTextureSnapshot& page,
        std::span<const TerminalVertex> vertices, std::uint32_t width, std::uint32_t height) noexcept;
    bool finishTerminalLineSubmission() noexcept;
}
