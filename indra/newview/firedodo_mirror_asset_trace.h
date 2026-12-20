// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "llextendedstatus.h"
#include "llhttpconstants.h"

#include <cstdlib>
#include <string_view>

// Keep the HTTP status available to the material callback when the generic
// asset request result is LL_ERR_ASSET_REQUEST_FAILED.
inline constexpr auto firedodoViewerAssetHttpForbidden = static_cast<LLExtStat>(HTTP_FORBIDDEN);

inline bool firedodoMirrorAssetTraceEnabled() noexcept
{
    static const bool enabled = []
    {
        const char* value = std::getenv("FIREDODO_D3D12_TRACE_MIRRORS");
        return value && std::string_view(value) == "1";
    }();
    return enabled;
}

inline const char* firedodoMirrorAssetRequestScheme(std::string_view url) noexcept
{
    if (url.starts_with("http://"))
    {
        return "http";
    }
    if (url.starts_with("https://"))
    {
        return "https";
    }
    return "other";
}

inline bool firedodoMirrorAssetUsesLindenCdn(std::string_view url) noexcept
{
    return url.starts_with("http://asset-cdn.glb.agni.lindenlab.com/") ||
        url.starts_with("https://asset-cdn.glb.agni.lindenlab.com/");
}
