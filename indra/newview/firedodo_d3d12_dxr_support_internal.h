// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef LL_FIREDODO_D3D12_DXR_SUPPORT_INTERNAL_H
#define LL_FIREDODO_D3D12_DXR_SUPPORT_INTERNAL_H

#include <d3d12.h>

namespace firedodo_d3d12
{
constexpr bool supportsInlineDxr(D3D12_RAYTRACING_TIER tier, bool bindlessShaderSupported,
                                 bool hasDevice5, bool hasCommandList4) noexcept
{
    return tier >= D3D12_RAYTRACING_TIER_1_1 && bindlessShaderSupported && hasDevice5 && hasCommandList4;
}
}

#endif
