// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// ============================================================================
// Firedodo Native D3D12 — Forward Alpha, Soft Particles & WBOIT Uber-Shader
// ============================================================================

cbuffer ForwardAlphaConstants : register(b0)
{
    row_major float4x4 uModelViewProjection;
    row_major float4x4 uModelView;
    float4 uBaseColorFactor;
    float4 uEmissiveAndSoftScale;   // rgb = emissive, w = invSoftParticleFadeDist
    float4 uSunDirAndAmbient;       // xyz = sunDir, w = ambientStrength
    float4 uScreenInvSizeAndFlags;  // xy = invScreenSize, z = useWboitWeights, w = alphaCutoff
};

Texture2D<float4> tParticleOrAlphaTex : register(t0);
Texture2D<float>  tOpaqueSceneDepth   : register(t1);

SamplerState sLinearWrap : register(s0);
SamplerState sPointClamp : register(s1);

struct VSInput
{
    float3 position : POSITION;
    float3 normal   : NORMAL;
    float2 uv       : TEXCOORD0;
    float4 color    : COLOR0;
};

struct VSOutput
{
    float4 positionCS : SV_POSITION;
    float3 normalV    : NORMAL;
    float2 uv         : TEXCOORD0;
    float4 color      : COLOR0;
    float  linearZ    : TEXCOORD1;
};

struct ForwardWboitOutput
{
    float4 accumTarget    : SV_TARGET0;
    float4 revealageTarget : SV_TARGET1;
};

VSOutput VSMain(VSInput input)
{
    VSOutput o;
    float4 pos4 = float4(input.position, 1.0);
    o.positionCS = mul(uModelViewProjection, pos4);
    float3 viewPos = mul(uModelView, pos4).xyz;
    o.normalV = normalize(mul((float3x3)uModelView, input.normal) + float3(0.0, 0.0, 1e-6));
    o.uv = input.uv;
    o.color = input.color;
    o.linearZ = max(-viewPos.z, 0.05);
    return o;
}

ForwardWboitOutput PSMain(VSOutput input)
{
    ForwardWboitOutput outWboit;

    float4 texSample = tParticleOrAlphaTex.Sample(sLinearWrap, input.uv);
    float4 base = texSample * uBaseColorFactor * input.color;
    if (uScreenInvSizeAndFlags.w > 0.0 && base.a < uScreenInvSizeAndFlags.w)
        discard;

    float2 screenUv = input.positionCS.xy * uScreenInvSizeAndFlags.xy;
    float sceneDepth = tOpaqueSceneDepth.SampleLevel(sPointClamp, screenUv, 0.0);
    float softFade = 1.0;
    if (uEmissiveAndSoftScale.w > 0.0 && sceneDepth < 0.999999)
    {
        float depthDelta = max(sceneDepth - input.positionCS.z, 0.0);
        softFade = saturate(depthDelta * uEmissiveAndSoftScale.w);
    }

    float alpha = saturate(base.a * softFade);
    float3 N = normalize(input.normalV);
    float3 L = normalize(uSunDirAndAmbient.xyz);
    float ndl = max(abs(dot(N, L)), 0.30);
    float3 litColor = base.rgb * (uSunDirAndAmbient.w + (1.0 - uSunDirAndAmbient.w) * ndl) + uEmissiveAndSoftScale.rgb;

    if (uScreenInvSizeAndFlags.z > 0.5)
    {
        // McGuire & Bavoil Weighted Blended OIT weight function
        float zWeight = clamp(0.03 / (1e-5 + pow(input.linearZ / 200.0, 4.0)), 1e-2, 3e3);
        float w = max(min(1.0, max(max(litColor.r, litColor.g), max(litColor.b, alpha)) * 40.0 + 0.01), 1e-2);
        float weight = alpha * w * w * zWeight;
        outWboit.accumTarget = float4(litColor * alpha * weight, alpha * weight);
        outWboit.revealageTarget = float4(alpha, alpha, alpha, alpha);
    }
    else
    {
        outWboit.accumTarget = float4(litColor, alpha);
        outWboit.revealageTarget = float4(1.0 - alpha, 0.0, 0.0, 1.0);
    }
    return outWboit;
}
