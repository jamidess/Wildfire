// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// ============================================================================
// Firedodo Native D3D12 — Batched 2D UI, HUD, Font Glyph & 9-Slice Uber-Shader
// Replaces legacy OpenGL immediate-mode LLRender::flush() UI batches
// ============================================================================

cbuffer UiBatchConstants : register(b0)
{
    row_major float4x4 uOrthoProjection;
    float4 uUiTranslationAndScale; // xy = translation, zw = scale
    float4 uViewportAndColorGuard; // xy = invViewportSize, z = minLumaGuard, w = srgbOutput
};

Texture2D<float4> tUiAtlasTex : register(t0);
SamplerState      sUiSampler  : register(s0);

struct VSInput
{
    float2 position : POSITION;
    float2 uv       : TEXCOORD0;
    float4 color    : COLOR0;
};

struct VSOutput
{
    float4 positionCS : SV_POSITION;
    float2 uv         : TEXCOORD0;
    float4 color      : COLOR0;
};

VSOutput VSMain(VSInput input)
{
    VSOutput o;
    float2 transformedPos = (input.position + uUiTranslationAndScale.xy) * uUiTranslationAndScale.zw;
    o.positionCS = mul(uOrthoProjection, float4(transformedPos, 0.0, 1.0));
    o.uv = input.uv;
    o.color = input.color;
    return o;
}

float4 PSMain(VSOutput input) : SV_TARGET0
{
    float4 texSample;
    if (uViewportAndColorGuard.w > 2.5f)
    {
        uint width, height;
        tUiAtlasTex.GetDimensions(width, height);
        texSample = tUiAtlasTex.Load(int3(int2(frac(input.uv) * float2(width, height)), 0));
    }
    else
    {
        texSample = tUiAtlasTex.SampleLevel(sUiSampler, input.uv, 0.0);
    }
    float4 outColor = saturate(texSample * input.color);

    // Protect UI panels/text against accidental degenerate all-black color modulation
    if (uViewportAndColorGuard.z > 0.0 && outColor.a > 0.05)
    {
        float luma = dot(outColor.rgb, float3(0.2126, 0.7152, 0.0722));
        if (luma < uViewportAndColorGuard.z && dot(texSample.rgb, float3(0.333, 0.333, 0.333)) > 0.25)
        {
            float boost = uViewportAndColorGuard.z / max(luma, 1e-3);
            outColor.rgb = saturate(outColor.rgb * min(boost, 4.0));
        }
    }
    return outColor;
}
