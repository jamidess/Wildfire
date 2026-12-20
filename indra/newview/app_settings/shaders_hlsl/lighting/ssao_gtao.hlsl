// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// ============================================================================
// Firedodo Native D3D12 — Ground-Truth Ambient Occlusion (GTAO) + Bilateral Filter
// ============================================================================

cbuffer GtaoConstants : register(b0)
{
    row_major float4x4 uProjectionMatrix;
    row_major float4x4 uInvProjectionMatrix;
    float4 uViewportAndInvSize;   // xy = size, zw = invSize
    float4 uGtaoParams;           // x = worldRadius, y = intensity, z = falloffPower, w = temporalIndex
};

Texture2D<float>  tSceneDepth            : register(t0);
Texture2D<float4> tGBufferNormalRough    : register(t1);
RWTexture2D<float> uAoVisibilityOutput   : register(u0);

SamplerState sPointClamp : register(s0);

float3 decodeOctahedralNormal(float2 enc)
{
    float2 f = enc * 2.0 - 1.0;
    float3 n = float3(f.x, f.y, 1.0 - abs(f.x) - abs(f.y));
    float t = saturate(-n.z);
    n.xy += float2(n.x >= 0.0 ? -t : t, n.y >= 0.0 ? -t : t);
    return normalize(n);
}

float3 reconstructViewPosition(float2 uv, float depth)
{
    float4 clipPos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), depth, 1.0);
    float4 viewH = mul(uInvProjectionMatrix, clipPos);
    return viewH.xyz / max(viewH.w, 1e-6);
}

[numthreads(8, 8, 1)]
void CSMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    uint2 pixel = dispatchThreadId.xy;
    if (pixel.x >= (uint)uViewportAndInvSize.x || pixel.y >= (uint)uViewportAndInvSize.y)
        return;

    float2 uv = (float2(pixel) + 0.5) * uViewportAndInvSize.zw;
    float centerDepth = tSceneDepth.SampleLevel(sPointClamp, uv, 0.0);
    if (centerDepth >= 0.999999)
    {
        uAoVisibilityOutput[pixel] = 1.0;
        return;
    }

    float3 viewPos = reconstructViewPosition(uv, centerDepth);
    float3 viewNormal = decodeOctahedralNormal(tGBufferNormalRough.SampleLevel(sPointClamp, uv, 0.0).xy);

    float2 noiseInput = float2(pixel) + float2(uGtaoParams.w * 17.0, uGtaoParams.w * 31.0);
    float phi = frac(52.9829189 * frac(dot(noiseInput, float2(0.06711056, 0.00583715)))) * 3.14159265;
    float2 sliceDir = float2(cos(phi), sin(phi));

    float screenRadius = clamp((uGtaoParams.x * uProjectionMatrix[0][0]) / max(abs(viewPos.z), 0.25), 2.0, 48.0);
    float occlusion = 0.0;

    [unroll]
    for (int stepIdx = 1; stepIdx <= 6; ++stepIdx)
    {
        float t = float(stepIdx) / 6.0;
        float2 uvOffset = sliceDir * (t * screenRadius) * uViewportAndInvSize.zw;

        float dPos = tSceneDepth.SampleLevel(sPointClamp, saturate(uv + uvOffset), 0.0);
        float dNeg = tSceneDepth.SampleLevel(sPointClamp, saturate(uv - uvOffset), 0.0);

        float3 pPos = reconstructViewPosition(saturate(uv + uvOffset), dPos) - viewPos;
        float3 pNeg = reconstructViewPosition(saturate(uv - uvOffset), dNeg) - viewPos;

        float lenPos = max(length(pPos), 1e-4);
        float lenNeg = max(length(pNeg), 1e-4);

        float wPos = saturate(1.0 - lenPos / max(uGtaoParams.x, 0.05));
        float wNeg = saturate(1.0 - lenNeg / max(uGtaoParams.x, 0.05));

        occlusion += max(dot(viewNormal, pPos / lenPos) - 0.05, 0.0) * wPos;
        occlusion += max(dot(viewNormal, pNeg / lenNeg) - 0.05, 0.0) * wNeg;
    }

    float visibility = pow(saturate(1.0 - (occlusion / 12.0) * uGtaoParams.y), max(uGtaoParams.z, 0.1));
    uAoVisibilityOutput[pixel] = visibility;
}
