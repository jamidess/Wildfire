// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <cmath>
#include <cstddef>

struct ID3D12Resource;

namespace firedodo_native
{
// Effective stock controls, not a fabricated exposure multiplier. This first
// frozen generation uses exposureF without USE_LAST_EXPOSURE and previous
// display-space glow is explicitly zero. Temporal adaptation is a later port.
struct ExposureParameters
{
    float coefficient=.5f;
    float exposureMin=1.f;
    float exposureMax=1.f;
    float diffuseLuminanceScale=.5f;
    bool valid() const
    {
        return std::isfinite(coefficient) && coefficient>0.f &&
            std::isfinite(exposureMin) && std::isfinite(exposureMax) &&
            std::isfinite(diffuseLuminanceScale) && diffuseLuminanceScale>=0.f;
    }
};

// Original opaque G-buffer layers in actual composition order. Both resources
// enter/leave PIXEL_SHADER_RESOURCE|NON_PIXEL_SHADER_RESOURCE. Depth is the
// original opaque depth, not later forward/water depth. Equal-depth later
// layers win just as the opaque scene's LEQUAL composer does.
struct ExposureLayerSource
{
    ID3D12Resource* normal=nullptr;
    ID3D12Resource* depth=nullptr;
};
inline constexpr std::size_t exposureMaxLayers=9;
}
