// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_sky_texture.h"
#include <d3d12.h>

namespace firedodo_native
{
// GL texture MAX_LEVEL limits images without changing MIN/MAG selection.
// A zero D3D sampler ceiling would instead select MAG_LINEAR for a minifying
// mixed-filter footprint. Keep that decision intact; the owned SRV limits the
// accessible mip images. The existing snapshot/PSO bounds allow LOD 0..13.
inline float skyTextureNativeMaxLOD(SkyTextureFilter filter,std::size_t mipCount)
{
    return filter==SkyTextureFilter::NearestMipLinear?13.f:
        skyTextureUsesMips(filter)?static_cast<float>(mipCount-1):0.f;
}
// Preserve the three established modes; the fourth is the exact GL
// NEAREST_MIPMAP_LINEAR minification + LINEAR magnification combination.
inline D3D12_FILTER skyTextureNativeFilter(SkyTextureFilter filter)
{
    return filter==SkyTextureFilter::Point?D3D12_FILTER_MIN_MAG_MIP_POINT:
        filter==SkyTextureFilter::Linear?D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT:
        filter==SkyTextureFilter::NearestMipLinear?D3D12_FILTER_MIN_POINT_MAG_MIP_LINEAR:
        D3D12_FILTER_MIN_MAG_MIP_LINEAR;
}
}
