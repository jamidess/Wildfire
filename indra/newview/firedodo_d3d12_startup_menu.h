// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_d3d12_debug_text_atlas.h"
#include "firedodo_d3d12_login_media.h"

namespace firedodo_d3d12_startup_menu
{
using firedodo_d3d12_login_media::PixelRect;

inline bool enabled() noexcept
{
    static const bool active = [] {
        const char* value = std::getenv("FIREDODO_D3D12_LOGIN_MENU_NATIVE");
        return value && std::strcmp(value, "1") == 0;
    }();
    return active;
}

inline bool validClip(PixelRect clip, std::uint32_t width, std::uint32_t height) noexcept
{
    return !clip.empty() && clip.left >= 0 && clip.top >= 0 &&
        static_cast<std::uint32_t>(clip.right) <= width && static_cast<std::uint32_t>(clip.bottom) <= height;
}

using firedodo_d3d12_debug_text::FullOverlayRun;
using firedodo_d3d12_debug_text::TerminalVertex;

// Caller has already proved this exact clipped strip safe after root draw.
bool claimLateDraw(const void* owner, PixelRect clip, std::uint32_t width, std::uint32_t height,
    std::span<const firedodo_native::SkyTextureSnapshot> pages, std::span<const TerminalVertex> vertices,
    std::span<const FullOverlayRun> runs) noexcept;
bool finishSubmission(const void* owner) noexcept;
}
