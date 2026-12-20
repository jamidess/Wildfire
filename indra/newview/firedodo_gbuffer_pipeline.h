// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <d3d12.h>
#include <array>

namespace firedodo_gbuffer_pipeline
{
inline std::array<D3D12_STATIC_SAMPLER_DESC, 6> materialSamplers()
{
    std::array<D3D12_STATIC_SAMPLER_DESC, 6> result = {};
    for (UINT i = 0; i < result.size(); ++i)
    {
        auto& sampler = result[i];
        sampler.Filter = i == 0 ? D3D12_FILTER_MIN_MAG_MIP_POINT :
            (i == 1 ? D3D12_FILTER_MIN_MAG_MIP_LINEAR : D3D12_FILTER_ANISOTROPIC);
        sampler.MaxAnisotropy = i <= 1 ? 1 : 1u << (i - 1);
        sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        sampler.MaxLOD = D3D12_FLOAT32_MAX;
        sampler.ShaderRegister = i;
        sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    }
    return result;
}

// Legacy volume alpha uses GL_BACK culling and GL_CCW front faces. The live
// shader preserves GL clip-space XY; match that winding in the private pass.
// Diagnostic atlas projections remain two-sided so every material is testable.
inline void configureReplacementRasterizer(D3D12_RASTERIZER_DESC& rasterizer)
{
    rasterizer.CullMode = D3D12_CULL_MODE_BACK;
    rasterizer.FrontCounterClockwise = TRUE;
}

inline void configureStraightMaterial(D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc)
{
    // Keep RGB even at zero diffuse alpha: lighting may still emit glare.
    desc.BlendState.IndependentBlendEnable = TRUE;
    desc.BlendState.RenderTarget[0].BlendEnable = FALSE;
}
}
