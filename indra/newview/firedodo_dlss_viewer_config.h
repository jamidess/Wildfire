// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <cstddef>

#ifndef FIREDODO_HAS_NVIDIA_NGX_SDK
#  if defined(__has_include) && __has_include(<nvsdk_ngx_defs.h>)
#    define FIREDODO_HAS_NVIDIA_NGX_SDK 1
#  else
#    define FIREDODO_HAS_NVIDIA_NGX_SDK 0
#  endif
#endif

#if FIREDODO_HAS_NVIDIA_NGX_SDK
#  include <nvsdk_ngx_defs.h>
#endif

namespace firedodo_dlss
{
// Current viewer supplies post-tonemap color, ordinary depth and unjittered
// motion at INPUT resolution. Do not reuse native HDR fixture flags here.
inline constexpr int viewerFeatureFlags()
{
#if FIREDODO_HAS_NVIDIA_NGX_SDK
    return static_cast<int>(NVSDK_NGX_DLSS_Feature_Flags_MVLowRes);
#else
    return 0;
#endif
}
}
