// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <cmath>
#include <cstdint>
#include <optional>

class LLImageRaw;

namespace firedodo_d3d12_startup_screen
{
    struct Viewport
    {
        float x, y, width, height;
    };

    inline std::optional<Viewport> centerCover(float left, float top, float width, float height,
        float imageAspect, float viewAspect) noexcept
    {
        if (!(width > 0.f && height > 0.f && imageAspect > 0.f && viewAspect > 0.f)) return {};
        if (imageAspect > viewAspect)
        {
            const float scale = imageAspect / viewAspect;
            left -= 0.5f * (scale - 1.f) * width;
            width *= scale;
        }
        else
        {
            const float scale = viewAspect / imageAspect;
            top -= 0.5f * (scale - 1.f) * height;
            height *= scale;
        }
        // D3D12 viewport bounds also apply to the part outside the scissor.
        if (!(std::isfinite(width) && std::isfinite(height) && left >= -32768.f && top >= -32768.f &&
            left + width <= 32767.f && top + height <= 32767.f)) return {};
        return Viewport{left, top, width, height};
    }

    inline bool coversFramebuffer(const Viewport& viewport, std::uint32_t width, std::uint32_t height) noexcept
    {
        // UI layout rounds up to logical pixels. Overscan is fine as long
        // as the viewport covers every physical pixel center.
        return width && height && viewport.x < 0.5f && viewport.y < 0.5f &&
            viewport.x + viewport.width > static_cast<float>(width) - 0.5f &&
            viewport.y + viewport.height > static_cast<float>(height) - 0.5f;
    }

    void beginFrame() noexcept;
    void releaseImage() noexcept;
    bool claimDraw(const LLImageRaw& image, const Viewport& viewport, std::uint32_t width, std::uint32_t height);
    bool holdAfterPresentAttempt(bool directRendered) noexcept;
}
