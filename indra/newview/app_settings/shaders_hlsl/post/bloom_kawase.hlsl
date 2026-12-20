// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// ============================================================================
// Firedodo Native D3D12 — Dual-Kawase HDR Bloom Downsample (13-Tap Karis) &
// 9-Tap Tent Filter Upsample Compute Shader
// ============================================================================

cbuffer BloomKawaseConstants : register(b0)
{
    float4 uTexelSizeAndThreshold; // xy = dstInvSize, z = bloomThreshold, w = softKnee
    float4 uUpsampleRadiusAndMode; // x = sampleRadius, y = bloomIntensity, z = isUpsamplePass, w = karisAverage
};

Texture2D<float4>   tSourceMip : register(t0);
RWTexture2D<float4> uTargetMip : register(u0);

SamplerState sLinearClamp : register(s0);

float karisWeight(float3 c)
{
    float luma = dot(c, float3(0.2126, 0.7152, 0.0722));
    return 1.0 / (1.0 + luma);
}

float3 prefilterThreshold(float3 color, float threshold, float knee)
{
    float brightness = max(color.r, max(color.g, color.b));
    float soft = clamp(brightness - threshold + knee, 0.0, 2.0 * knee);
    soft = (soft * soft) / max(4.0 * knee, 1e-4);
    float contribution = max(soft, brightness - threshold) / max(brightness, 1e-4);
    return color * saturate(contribution);
}

[numthreads(8, 8, 1)]
void CSMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    uint2 pixel = dispatchThreadId.xy;
    float2 uv = (float2(pixel) + 0.5) * uTexelSizeAndThreshold.xy;
    if (any(uv >= 1.0))
        return;

    float2 d = uTexelSizeAndThreshold.xy * max(uUpsampleRadiusAndMode.x, 1.0);

    if (uUpsampleRadiusAndMode.z < 0.5)
    {
        // 5-box / 13-tap Dual-Kawase downsample with Karis firefly suppression
        float3 c0 = tSourceMip.SampleLevel(sLinearClamp, uv, 0.0).rgb;
        float3 c1 = tSourceMip.SampleLevel(sLinearClamp, uv + float2(-d.x, -d.y), 0.0).rgb;
        float3 c2 = tSourceMip.SampleLevel(sLinearClamp, uv + float2( d.x, -d.y), 0.0).rgb;
        float3 c3 = tSourceMip.SampleLevel(sLinearClamp, uv + float2(-d.x,  d.y), 0.0).rgb;
        float3 c4 = tSourceMip.SampleLevel(sLinearClamp, uv + float2( d.x,  d.y), 0.0).rgb;

        if (uUpsampleRadiusAndMode.w > 0.5)
        {
            c0 = prefilterThreshold(c0, uTexelSizeAndThreshold.z, uTexelSizeAndThreshold.w);
            c1 = prefilterThreshold(c1, uTexelSizeAndThreshold.z, uTexelSizeAndThreshold.w);
            c2 = prefilterThreshold(c2, uTexelSizeAndThreshold.z, uTexelSizeAndThreshold.w);
            c3 = prefilterThreshold(c3, uTexelSizeAndThreshold.z, uTexelSizeAndThreshold.w);
            c4 = prefilterThreshold(c4, uTexelSizeAndThreshold.z, uTexelSizeAndThreshold.w);

            float w0 = karisWeight(c0) * 0.5;
            float w1 = karisWeight(c1) * 0.125;
            float w2 = karisWeight(c2) * 0.125;
            float w3 = karisWeight(c3) * 0.125;
            float w4 = karisWeight(c4) * 0.125;
            float wSum = max(w0 + w1 + w2 + w3 + w4, 1e-5);
            uTargetMip[pixel] = float4((c0 * w0 + c1 * w1 + c2 * w2 + c3 * w3 + c4 * w4) / wSum, 1.0);
        }
        else
        {
            uTargetMip[pixel] = float4(c0 * 0.5 + (c1 + c2 + c3 + c4) * 0.125, 1.0);
        }
    }
    else
    {
        // 9-tap 3x3 tent filter upsample
        float3 s = 0.0;
        s += tSourceMip.SampleLevel(sLinearClamp, uv + float2(-d.x, -d.y), 0.0).rgb * 1.0;
        s += tSourceMip.SampleLevel(sLinearClamp, uv + float2( 0.0, -d.y), 0.0).rgb * 2.0;
        s += tSourceMip.SampleLevel(sLinearClamp, uv + float2( d.x, -d.y), 0.0).rgb * 1.0;
        s += tSourceMip.SampleLevel(sLinearClamp, uv + float2(-d.x,  0.0), 0.0).rgb * 2.0;
        s += tSourceMip.SampleLevel(sLinearClamp, uv,                      0.0).rgb * 4.0;
        s += tSourceMip.SampleLevel(sLinearClamp, uv + float2( d.x,  0.0), 0.0).rgb * 2.0;
        s += tSourceMip.SampleLevel(sLinearClamp, uv + float2(-d.x,  d.y), 0.0).rgb * 1.0;
        s += tSourceMip.SampleLevel(sLinearClamp, uv + float2( 0.0,  d.y), 0.0).rgb * 2.0;
        s += tSourceMip.SampleLevel(sLinearClamp, uv + float2( d.x,  d.y), 0.0).rgb * 1.0;

        float3 prev = uTargetMip[pixel].rgb;
        uTargetMip[pixel] = float4(prev + (s * (1.0 / 16.0)) * uUpsampleRadiusAndMode.y, 1.0);
    }
}
