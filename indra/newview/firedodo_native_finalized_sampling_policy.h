// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Packet-local native draw sampling; never changes source/cache interpretation.
// PreserveCaptured is the existing behavior. GeneratedTrilinear deliberately
// samples a verified complete generated float chain for captured Linear only.
#pragma once
#include "firedodo_native_sky_texture.h"

namespace firedodo_native
{
enum class NativeFinalizedSamplingPolicy : unsigned
{
    PreserveCaptured = 0,
    GeneratedTrilinear = 1
};

inline bool validNativeFinalizedSamplingPolicy(NativeFinalizedSamplingPolicy policy) noexcept
{
    return policy == NativeFinalizedSamplingPolicy::PreserveCaptured ||
        policy == NativeFinalizedSamplingPolicy::GeneratedTrilinear;
}

inline bool nativeFinalizedSamplingSupportsFilter(NativeFinalizedSamplingPolicy policy,
    SkyTextureFilter filter) noexcept
{
    if (!validNativeFinalizedSamplingPolicy(policy) ||
        static_cast<unsigned>(filter) > static_cast<unsigned>(SkyTextureFilter::NearestMipLinear)) return false;
    return policy == NativeFinalizedSamplingPolicy::PreserveCaptured || filter == SkyTextureFilter::Linear;
}
}
