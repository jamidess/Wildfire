// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// ============================================================================
// Firedodo Native D3D12 — Hi-Z Screen-Space Reflections (SSR) + Probe Fallback
// ============================================================================

cbuffer SsrConstants : register(b0)
{
    row_major float4x4 uViewProjectionMatrix;
    row_major float4x4 uInvViewProjectionMatrix;
    float4 uCameraOriginAndMaxRoughness; // xyz = cameraOrigin, w = maxRoughness
    float4 uViewportAndStepParams;       // xy = invSize, z = maxDistance, w = thickness
    uint4  uSsrFlags;                    // x = reverseZ (1/0)
};

Texture2D<float4> tSceneColorHdr          : register(t0);
Texture2D<float>  tSceneDepth             : register(t1);
Texture2D<float4> tGBufferNormalRoughness : register(t2);
Texture2D<float4> tFallbackEnvLatLong     : register(t3);
RWTexture2D<float4> uSsrOutput            : register(u0);

SamplerState sLinearClamp : register(s0);
SamplerState sPointClamp  : register(s1);

float3 decodeOctahedralNormal(float2 enc)
{
    float2 f = enc * 2.0 - 1.0;
    float3 n = float3(f.x, f.y, 1.0 - abs(f.x) - abs(f.y));
    float t = saturate(-n.z);
    n.xy += float2(n.x >= 0.0 ? -t : t, n.y >= 0.0 ? -t : t);
    return normalize(n);
}

float2 directionToLatLongUv(float3 dir)
{
    float3 d = normalize(dir);
    float u = atan2(d.y, d.x) * (0.5 / 3.14159265) + 0.5;
    float v = acos(clamp(d.z, -1.0, 1.0)) * (1.0 / 3.14159265);
    return float2(u, v);
}

[numthreads(8, 8, 1)]
void CSMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    uint2 pixel = dispatchThreadId.xy;
    float2 uv = (float2(pixel) + 0.5) * uViewportAndStepParams.xy;
    if (any(uv >= 1.0))
        return;

    float depth = tSceneDepth.SampleLevel(sPointClamp, uv, 0.0);
    const bool reverseZ = (uSsrFlags.x != 0u);
    const bool isSky = reverseZ ? (depth <= 1e-6) : (depth >= 0.999999);
    if (isSky)
    {
        uSsrOutput[pixel] = float4(0.0, 0.0, 0.0, 0.0);
        return;
    }

    float4 rt1 = tGBufferNormalRoughness.SampleLevel(sPointClamp, uv, 0.0);
    float roughness = rt1.z;
    if (roughness > uCameraOriginAndMaxRoughness.w)
    {
        uSsrOutput[pixel] = float4(0.0, 0.0, 0.0, 0.0);
        return;
    }

    float3 N = decodeOctahedralNormal(rt1.xy);
    float4 clipPos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), depth, 1.0);
    float4 worldH = mul(uInvViewProjectionMatrix, clipPos);
    float3 worldPos = worldH.xyz / max(worldH.w, 1e-6);

    float3 V = normalize(uCameraOriginAndMaxRoughness.xyz - worldPos);
    float3 R = reflect(-V, N);

    float3 rayOrigin = worldPos + N * 0.025;
    float stepLen = uViewportAndStepParams.z / 24.0;
    float2 hitUv = 0.0;
    float confidence = 0.0;

    [loop]
    for (uint stepIdx = 1u; stepIdx <= 24u; ++stepIdx)
    {
        float3 samplePos = rayOrigin + R * (float(stepIdx) * stepLen);
        float4 sampleClip = mul(uViewProjectionMatrix, float4(samplePos, 1.0));
        if (sampleClip.w <= 1e-5)
            break;

        float3 sampleNdc = sampleClip.xyz / sampleClip.w;
        float2 sampleUv = sampleNdc.xy * float2(0.5, -0.5) + 0.5;
        if (any(sampleUv < 0.0) || any(sampleUv > 1.0))
            break;

        float sceneD = tSceneDepth.SampleLevel(sPointClamp, sampleUv, 0.0);
        const bool sampleIsSky = reverseZ ? (sceneD <= 1e-6) : (sceneD >= 0.999999);
        float depthDiff = reverseZ ? (sceneD - sampleNdc.z) : (sampleNdc.z - sceneD);
        if (!sampleIsSky && depthDiff > 0.0 && depthDiff < uViewportAndStepParams.w)
        {
            hitUv = sampleUv;
            float2 borderFade = smoothstep(0.0, 0.12, sampleUv) * (1.0 - smoothstep(0.88, 1.0, sampleUv));
            confidence = borderFade.x * borderFade.y * saturate(1.0 - roughness / max(uCameraOriginAndMaxRoughness.w, 1e-3));
            break;
        }
    }

    float3 envFallback = tFallbackEnvLatLong.SampleLevel(sLinearClamp, directionToLatLongUv(R), roughness * 5.0).rgb;
    float3 ssrColor = confidence > 0.0
        ? lerp(envFallback, tSceneColorHdr.SampleLevel(sLinearClamp, hitUv, 0.0).rgb, confidence)
        : envFallback * saturate(1.0 - roughness);

    uSsrOutput[pixel] = float4(ssrColor, confidence);
}
