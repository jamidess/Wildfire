// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// ============================================================================
// Firedodo Native D3D12 — 4-Layer PBR Terrain Splatting G-Buffer Shader
// ============================================================================

cbuffer TerrainSplatConstants : register(b0)
{
    row_major float4x4 uModelViewProjection;
    row_major float4x4 uPrevModelViewProjection;
    row_major float4x4 uModelMatrix;
    float4 uHeightBandHeights;       // x = low, y = mid1, z = mid2, w = high
    float4 uSlopeAndDetailScale;     // x = rockSlopeStart, y = rockSlopeEnd, z = uvScale, w = macroScale
    float4 uLayerRoughness;          // per-layer roughness for layers 0..3
    float4 uWaterPlane;              // xyz = normal, w = d
};

Texture2D<float4> tLayer0Albedo : register(t0);
Texture2D<float4> tLayer1Albedo : register(t1);
Texture2D<float4> tLayer2Albedo : register(t2);
Texture2D<float4> tLayer3Albedo : register(t3);
Texture2D<float4> tSplatControl : register(t4);

SamplerState sTerrainWrap  : register(s0);
SamplerState sControlClamp : register(s1);

struct VSInput
{
    float3 position : POSITION;
    float3 normal   : NORMAL;
    float2 uv       : TEXCOORD0;
    float4 color    : COLOR0;
};

struct VSOutput
{
    float4 positionCS     : SV_POSITION;
    float4 currPositionCS : TEXCOORD0;
    float4 prevPositionCS : TEXCOORD1;
    float3 worldPos       : TEXCOORD2;
    float3 normalWS       : NORMAL;
    float2 uvControl      : TEXCOORD3;
    float2 uvDetail       : TEXCOORD4;
    float  clipDist       : SV_ClipDistance0;
};

struct GBufferOutput
{
    float4 rt0AlbedoMetallic  : SV_TARGET0;
    float4 rt1NormalRoughness : SV_TARGET1;
    float4 rt2EmissiveAo      : SV_TARGET2;
    float2 rt3MotionVectors   : SV_TARGET3;
};

float2 encodeOctahedralNormal(float3 n)
{
    n /= max(abs(n.x) + abs(n.y) + abs(n.z), 1e-6);
    if (n.z < 0.0)
    {
        float2 s = float2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
        n.xy = (1.0 - abs(n.yx)) * s;
    }
    return n.xy * 0.5 + 0.5;
}

VSOutput VSMain(VSInput input)
{
    VSOutput o;
    float4 pos4 = float4(input.position, 1.0);
    o.positionCS = mul(uModelViewProjection, pos4);
    o.currPositionCS = o.positionCS;
    o.prevPositionCS = mul(uPrevModelViewProjection, pos4);
    o.worldPos = mul(uModelMatrix, pos4).xyz;
    o.normalWS = normalize(mul((float3x3)uModelMatrix, input.normal));
    o.uvControl = input.uv;
    o.uvDetail = o.worldPos.xy * max(uSlopeAndDetailScale.z, 0.05);
    o.clipDist = dot(float4(o.worldPos, 1.0), uWaterPlane);
    return o;
}

GBufferOutput PSMain(VSOutput input)
{
    GBufferOutput outGB;

    float4 weights = tSplatControl.Sample(sControlClamp, input.uvControl);
    float slope = 1.0 - saturate(input.normalWS.z);
    float rockMask = smoothstep(uSlopeAndDetailScale.x, max(uSlopeAndDetailScale.y, uSlopeAndDetailScale.x + 0.05), slope);
    weights.z = max(weights.z, rockMask);
    float wSum = max(weights.x + weights.y + weights.z + weights.w, 1e-4);
    weights /= wSum;

    float4 c0 = tLayer0Albedo.Sample(sTerrainWrap, input.uvDetail);
    float4 c1 = tLayer1Albedo.Sample(sTerrainWrap, input.uvDetail);
    float4 c2 = tLayer2Albedo.Sample(sTerrainWrap, input.uvDetail);
    float4 c3 = tLayer3Albedo.Sample(sTerrainWrap, input.uvDetail);

    float3 blendedAlbedo = c0.rgb * weights.x + c1.rgb * weights.y + c2.rgb * weights.z + c3.rgb * weights.w;
    float blendedRoughness = dot(uLayerRoughness, weights);
    float3 N = normalize(input.normalWS);

    float2 currUv = (input.currPositionCS.xy / max(input.currPositionCS.w, 1e-6)) * float2(0.5, -0.5) + 0.5;
    float2 prevUv = (input.prevPositionCS.xy / max(input.prevPositionCS.w, 1e-6)) * float2(0.5, -0.5) + 0.5;

    outGB.rt0AlbedoMetallic = float4(saturate(blendedAlbedo), 0.0);
    outGB.rt1NormalRoughness = float4(encodeOctahedralNormal(N), clamp(blendedRoughness, 0.15, 0.98), 0.125);
    outGB.rt2EmissiveAo = float4(0.0, 0.0, 0.0, 1.0);
    outGB.rt3MotionVectors = currUv - prevUv;
    return outGB;
}
