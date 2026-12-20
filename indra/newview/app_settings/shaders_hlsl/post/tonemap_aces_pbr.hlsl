// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// ============================================================================
// Firedodo Native D3D12 — ACES Filmic & Khronos PBR Neutral Tonemapping +
// FidelityFX Contrast Adaptive Sharpening (CAS) + sRGB / HDR10 PQ Output
// ============================================================================

cbuffer TonemapAndCasConstants : register(b0)
{
    float4 uExposureAndBloom;       // x = adaptedExposure, y = bloomStrength, z = casSharpness, w = tonemapMode (0=ACES, 1=PBRNeutral)
    float4 uOutputSizeAndHdrMode;   // xy = invOutputSize, z = outputMode (0=sRGB, 1=HDR10_PQ, 2=scRGB_Linear), w = paperWhiteNits
};

Texture2D<float4> tResolvedSceneHdr : register(t0);
Texture2D<float4> tBloomTexture     : register(t1);

SamplerState sLinearClamp : register(s0);

struct VSOutput
{
    float4 positionCS : SV_POSITION;
    float2 uv         : TEXCOORD0;
};

VSOutput VSMain(uint vertexId : SV_VertexID)
{
    VSOutput o;
    o.uv = float2((vertexId << 1u) & 2u, vertexId & 2u);
    o.positionCS = float4(o.uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}

float3 acesFilmicTonemap(float3 x)
{
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return saturate((x * (a * x + b)) / (x * (c * x + d) + e));
}

float3 khronosPbrNeutralTonemap(float3 color)
{
    const float startCompression = 0.8 - 0.04;
    const float desaturation = 0.15;

    float x = min(color.r, min(color.g, color.b));
    float offset = x < 0.08 ? x - 6.25 * x * x : 0.04;
    color -= offset;

    float peak = max(color.r, max(color.g, color.b));
    if (peak < startCompression)
        return saturate(color);

    const float d = 1.0 - startCompression;
    float newPeak = 1.0 - d * d / (peak + d - startCompression);
    color *= newPeak / max(peak, 1e-5);

    float g = 1.0 - 1.0 / (desaturation * (peak - newPeak) + 1.0);
    return saturate(lerp(color, newPeak.xxx, g));
}

float3 linearToSrgb(float3 lin)
{
    float3 lo = lin * 12.92;
    float3 hi = 1.055 * pow(max(lin, 0.0), 1.0 / 2.4) - 0.055;
    return float3(
        lin.r <= 0.0031308 ? lo.r : hi.r,
        lin.g <= 0.0031308 ? lo.g : hi.g,
        lin.b <= 0.0031308 ? lo.b : hi.b);
}

float3 encodeSt2084Pq(float3 linearNits)
{
    float3 L = saturate(linearNits / 10000.0);
    const float m1 = 0.1593017578125;
    const float m2 = 78.84375;
    const float c1 = 0.8359375;
    const float c2 = 18.8515625;
    const float c3 = 18.6875;
    float3 Lm1 = pow(L, m1);
    return pow((c1 + c2 * Lm1) / (1.0 + c3 * Lm1), m2);
}

float4 PSMain(VSOutput input) : SV_TARGET0
{
    float2 uv = input.uv;
    float2 texel = uOutputSizeAndHdrMode.xy;

    // 5-tap Cross Contrast Adaptive Sharpening (CAS) in linear pre-tonemapped space
    float3 cCenter = tResolvedSceneHdr.SampleLevel(sLinearClamp, uv, 0.0).rgb;
    if (uExposureAndBloom.z > 0.001)
    {
        float3 cN = tResolvedSceneHdr.SampleLevel(sLinearClamp, uv + float2(0.0, -texel.y), 0.0).rgb;
        float3 cS = tResolvedSceneHdr.SampleLevel(sLinearClamp, uv + float2(0.0,  texel.y), 0.0).rgb;
        float3 cW = tResolvedSceneHdr.SampleLevel(sLinearClamp, uv + float2(-texel.x, 0.0), 0.0).rgb;
        float3 cE = tResolvedSceneHdr.SampleLevel(sLinearClamp, uv + float2( texel.x, 0.0), 0.0).rgb;

        float3 minRGB = min(cCenter, min(min(cN, cS), min(cW, cE)));
        float3 maxRGB = max(cCenter, max(max(cN, cS), max(cW, cE)));
        float3 amp = saturate(min(minRGB, 2.0 - maxRGB) / max(maxRGB, 1e-4));
        float3 w = -sqrt(amp) * lerp(0.125, 0.2, saturate(uExposureAndBloom.z));
        cCenter = max((cCenter + (cN + cS + cW + cE) * w) / (1.0 + 4.0 * w), 0.0);
    }

    float3 bloom = tBloomTexture.SampleLevel(sLinearClamp, uv, 0.0).rgb * uExposureAndBloom.y;
    float3 exposed = (cCenter + bloom) * max(uExposureAndBloom.x, 1e-3);

    uint outputMode = (uint)(uOutputSizeAndHdrMode.z + 0.5);
    if (outputMode == 2u)
    {
        // scRGB FP16 linear
        return float4(exposed, 1.0);
    }

    float3 tonemapped = (uExposureAndBloom.w > 0.5)
        ? khronosPbrNeutralTonemap(exposed)
        : acesFilmicTonemap(exposed);

    if (outputMode == 1u)
    {
        // HDR10 ST.2084 PQ
        float paperWhite = max(uOutputSizeAndHdrMode.w, 80.0);
        return float4(encodeSt2084Pq(tonemapped * paperWhite), 1.0);
    }

    return float4(linearToSrgb(tonemapped), 1.0);
}
