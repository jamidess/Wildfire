// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_sky_texture.h"
#include <cstdlib>
#include <new>
#include <span>

namespace firedodo_d3d12_login_media
{
    inline constexpr std::uint32_t kMaxDimension = 2048u;

    inline bool probeEnabled() noexcept
    {
        static const bool enabled = [] {
            const char* value = std::getenv("FIREDODO_D3D12_LOGIN_MEDIA_UPLOAD");
            return value && std::strcmp(value, "1") == 0;
        }();
        return enabled;
    }

    inline std::optional<firedodo_native::SkyTextureSnapshot> copyBottomUpBgra(
        std::span<const std::uint8_t> source, std::uint32_t width, std::uint32_t height,
        std::uint32_t rowPitch, std::uint64_t revision) noexcept
    {
        if (!revision || !width || !height || width > kMaxDimension || height > kMaxDimension) return {};
        const std::uint32_t rowBytes = width * 4u;
        if (rowPitch < rowBytes || source.size() < std::uint64_t(height - 1u) * rowPitch + rowBytes) return {};

        try
        {
            firedodo_native::SkyTextureSnapshot snapshot;
            snapshot.resource = 1u; // Private diagnostic texture, outside the asset cache.
            snapshot.revision = revision;
            snapshot.lastMip = 0u;
            snapshot.mips.resize(1u);
            auto& mip = snapshot.mips.front();
            mip.width = width;
            mip.height = height;
            mip.bytes.resize(std::size_t(rowBytes) * height);
            auto* destination = mip.bytes.data();
            for (std::uint32_t y = 0u; y < height; ++y)
            {
                const auto* src = source.data() + std::size_t(height - 1u - y) * rowPitch;
                auto* dst = destination + std::size_t(y) * rowBytes;
                for (std::uint32_t x = 0u; x < rowBytes; x += 4u)
                {
                    dst[x] = src[x + 2u];
                    dst[x + 1u] = src[x + 1u];
                    dst[x + 2u] = src[x];
                    // The login browser's legacy GL_RGB texture treats the page as opaque.
                    dst[x + 3u] = 255u;
                }
            }
            return snapshot;
        }
        catch (const std::bad_alloc&)
        {
            return {};
        }
    }

    inline bool composeEnabled() noexcept
    {
        static const bool enabled = [] {
            const char* value = std::getenv("FIREDODO_D3D12_LOGIN_MEDIA_COMPOSE");
            return value && std::strcmp(value, "1") == 0;
        }();
        return enabled;
    }

    inline bool captureEnabled() noexcept
    {
        static const bool enabled = [] {
            const char* value = std::getenv("FIREDODO_D3D12_LOGIN_MEDIA_COMPOSITE_CAPTURE");
            return value && std::strcmp(value, "1") == 0;
        }();
        return enabled;
    }

    inline bool deferGlEnabled() noexcept
    {
        static const bool enabled = [] {
            const char* value = std::getenv("FIREDODO_D3D12_LOGIN_MEDIA_DEFER_GL");
            return composeEnabled() && value && std::strcmp(value, "1") == 0;
        }();
        return enabled;
    }

    struct PixelRect
    {
        std::int32_t left, top, right, bottom;
        bool empty() const noexcept { return left >= right || top >= bottom; }
    };

    struct Placement
    {
        PixelRect viewport, clip;
        std::uint32_t targetWidth, targetHeight;
    };

    bool stage(std::span<const std::uint8_t> source, std::uint32_t width, std::uint32_t height,
        const void* browser) noexcept;
    void invalidate(const void* browser) noexcept;
    void beginOverlay() noexcept;
    void noteLegacyDraw() noexcept;
    bool claimDraw(const void* browser, std::uint32_t width, std::uint32_t height, const Placement& placement) noexcept;
    void captureComposed(std::uint64_t presentCount, std::uint32_t width, std::uint32_t height) noexcept;
}
