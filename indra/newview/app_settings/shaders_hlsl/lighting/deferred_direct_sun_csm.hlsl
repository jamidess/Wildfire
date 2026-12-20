// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// ============================================================================
// Firedodo Native D3D12 — Deferred Direct Sun/Moon Lighting + 4-Cascade CSM
// 16-tap Vogel Disk Poisson PCF + Cook-Torrance GGX Microfacet BRDF
// ============================================================================

cbuffer DeferredDirectSunConstants : register(b0)
{
    row_major float4x4 uInvViewProjection;
    row_major float4x4 uShadowMatrix[4];
    float4 uCascadeSplitsViewZ;      // view-space Z split distances for cascades 0..3
    float4 uSunDirectionAndShadow;   // xyz = normalized sun/moon dir, w = shadowStrength
    float4 uSunColorAndIntensity;    // rgb = linear sun/moon radiance, w = ambientStrength
    float4 uSkyAmbientZenith;        // rgb = zenith sky ambient, w = cloudShadowCoverage
    float4 uSkyAmbientGround;        // rgb = ground bounce ambient, w = sssScale
    float4 uCameraOriginAndFar;      // xyz = cameraOrigin, w = farClip
    float4 uShadowTexelAndBias;      // x = invShadowSize, y = normalBias, z = depthBias, w = pcssRadius
};

Texture2D<float4> tGBufferAlbedoMetallic  : register(t0);
Texture2D<float4> tGBufferNormalRoughness : register(t1);
Texture2D<float4> tGBufferEmissiveAo      : register(t2);
Texture2D<float>  tSceneDepth             : register(t3);
Texture2DArray<float> tShadowCascades     : register(t4);
Texture2D<float>  tSsaoVisibility         : register(t5);

SamplerState sPointClamp             : register(s0);
SamplerComparisonState sShadowCmp    : register(s1);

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

float3 decodeOctahedralNormal(float2 enc)
{
    float2 f = enc * 2.0 - 1.0;
    float3 n = float3(f.x, f.y, 1.0 - abs(f.x) - abs(f.y));
    float t = saturate(-n.z);
    n.xy += float2(n.x >= 0.0 ? -t : t, n.y >= 0.0 ? -t : t);
    return normalize(n);
}

float2 vogelDiskSample(uint sampleIdx, uint numSamples, float phi)
{
    const float kGoldenAngle = 2.39996323;
    float r = sqrt((float(sampleIdx) + 0.5) / float(numSamples));
    float theta = float(sampleIdx) * kGoldenAngle + phi;
    return float2(cos(theta), sin(theta)) * r;
}

float evaluateCascadeShadow16Tap(float3 worldPos, float3 N, float viewDistance, float2 screenPixel)
{
    uint cascadeIdx = 0u;
    if (viewDistance > uCascadeSplitsViewZ.z) cascadeIdx = 3u;
    else if (viewDistance > uCascadeSplitsViewZ.y) cascadeIdx = 2u;
    else if (viewDistance > uCascadeSplitsViewZ.x) cascadeIdx = 1u;

    float3 biasedPos = worldPos + N * uShadowTexelAndBias.y * (1.0 + float(cascadeIdx) * 0.75);
    float4 shadowClip = mul(uShadowMatrix[cascadeIdx], float4(biasedPos, 1.0));
    float3 shadowNdc = shadowClip.xyz / max(shadowClip.w, 1e-6);
    float2 shadowUv = shadowNdc.xy * float2(0.5, -0.5) + 0.5;
    float receiverDepth = shadowNdc.z - uShadowTexelAndBias.z;

    if (any(shadowUv < 0.001) || any(shadowUv > 0.999) || receiverDepth <= 0.0 || receiverDepth >= 1.0)
        return 1.0;

    float noisePhi = frac(52.9829189 * frac(dot(screenPixel, float2(0.06711056, 0.00583715)))) * 6.2831853;
    float filterRadius = uShadowTexelAndBias.x * uShadowTexelAndBias.w;
    float shadowAcc = 0.0;

    [unroll]
    for (uint s = 0u; s < 16u; ++s)
    {
        float2 offset = vogelDiskSample(s, 16u, noisePhi) * filterRadius;
        shadowAcc += tShadowCascades.SampleCmpLevelZero(
            sShadowCmp,
            float3(shadowUv + offset, float(cascadeIdx)),
            receiverDepth);
    }
    return lerp(1.0, shadowAcc * (1.0 / 16.0), saturate(uSunDirectionAndShadow.w));
}

float4 PSMain(VSOutput input) : SV_TARGET0
{
    float depth = tSceneDepth.SampleLevel(sPointClamp, input.uv, 0.0);
    if (depth >= 0.999999)
    {
        return float4(uSkyAmbientZenith.rgb, 1.0);
    }

    float4 rt0 = tGBufferAlbedoMetallic.SampleLevel(sPointClamp, input.uv, 0.0);
    float4 rt1 = tGBufferNormalRoughness.SampleLevel(sPointClamp, input.uv, 0.0);
    float4 rt2 = tGBufferEmissiveAo.SampleLevel(sPointClamp, input.uv, 0.0);
    float ssao = tSsaoVisibility.SampleLevel(sPointClamp, input.uv, 0.0);

    float3 albedo = rt0.rgb;
    float metallic = saturate(rt0.a);
    float3 N = decodeOctahedralNormal(rt1.xy);
    float roughness = clamp(rt1.z, 0.04, 1.0);
    float ao = saturate(rt2.a * ssao);

    float4 clipPos = float4(input.uv * float2(2.0, -2.0) + float2(-1.0, 1.0), depth, 1.0);
    float4 worldPosH = mul(uInvViewProjection, clipPos);
    float3 worldPos = worldPosH.xyz / max(worldPosH.w, 1e-6);

    float3 V = normalize(uCameraOriginAndFar.xyz - worldPos);
    float3 L = normalize(uSunDirectionAndShadow.xyz);
    float3 H = normalize(V + L);

    float NdotL = saturate(dot(N, L));
    float NdotV = max(dot(N, V), 1e-4);
    float NdotH = saturate(dot(N, H));
    float VdotH = saturate(dot(V, H));

    float viewDist = length(uCameraOriginAndFar.xyz - worldPos);
    float shadow = evaluateCascadeShadow16Tap(worldPos, N, viewDist, input.positionCS.xy);

    // Cook-Torrance GGX microfacet BRDF
    float a = roughness * roughness;
    float a2 = max(a * a, 1e-4);
    float denomD = (NdotH * NdotH) * (a2 - 1.0) + 1.0;
    float D = a2 / max(3.14159265 * denomD * denomD, 1e-5);

    float k = ((roughness + 1.0) * (roughness + 1.0)) * 0.125;
    float Gv = NdotV / (NdotV * (1.0 - k) + k);
    float Gl = NdotL / (NdotL * (1.0 - k) + k);
    float G = Gv * Gl;

    float3 F0 = lerp(float3(0.04, 0.04, 0.04), albedo, metallic);
    float3 F = F0 + (1.0 - F0) * pow(1.0 - VdotH, 5.0);

    float3 specular = (D * G * F) / max(4.0 * NdotV * NdotL, 1e-4);
    float3 kD = (1.0 - F) * (1.0 - metallic);
    float3 diffuse = kD * albedo * (1.0 / 3.14159265);

    float3 directRadiance = (diffuse + specular) * uSunColorAndIntensity.rgb * NdotL * shadow;

    float hemiBlend = saturate(N.z * 0.5 + 0.5);
    float3 skyAmbient = lerp(uSkyAmbientGround.rgb, uSkyAmbientZenith.rgb, hemiBlend);
    float3 indirectDiffuse = albedo * (1.0 - metallic * 0.85) * skyAmbient * uSunColorAndIntensity.w * ao;

    float3 totalHdr = directRadiance + indirectDiffuse + rt2.rgb;
    return float4(max(totalHdr, 0.0), 1.0);
}
