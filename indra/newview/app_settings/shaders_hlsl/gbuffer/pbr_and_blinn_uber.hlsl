// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// ============================================================================
// Firedodo Native D3D12 — G-Buffer PBR + Legacy Blinn-Phong Uber-Shader
// Shader Model 6.6 / 5.0 compatible (DXC & D3DCompile)
// ============================================================================

cbuffer GBufferUberConstants : register(b0)
{
    row_major float4x4 uModelViewProjection;
    row_major float4x4 uPrevModelViewProjection;
    row_major float4x4 uModelView;
    row_major float4x4 uModelMatrix;
    float4 uNormalRow0;
    float4 uNormalRow1;
    float4 uNormalRow2;
    float4 uUvRow0[4];
    float4 uUvRow1[4];
    float4 uBaseColorFactor;
    float4 uEmissiveAndCutoff;       // rgb = emissiveFactor, w = alphaCutoff
    float4 uPbrAndMaterialParams;    // x = metallic, y = roughness, z = materialFamily, w = maxMip
    float4 uCameraJitterAndResolution; // xy = currentJitterUV, zw = prevJitterUV
    float4 uMultiSrvAndSkinParams;   // x = slotCount, y = normalScale, z = occlusionStrength, w = skinJointCount
    float4 uSkinPaletteRows[330];    // 110 joints * 3x4 affine rows
};

Texture2D<float4> tBaseColor         : register(t0);
Texture2D<float4> tNormalMap         : register(t1);
Texture2D<float4> tMetallicRoughness : register(t2);
Texture2D<float4> tEmissiveMap       : register(t3);

SamplerState sAnisoWrap : register(s0);
SamplerState sLinearClamp : register(s1);

struct VSInput
{
    float3 position : POSITION;
    float3 normal   : NORMAL;
    float2 uv       : TEXCOORD0;
    float4 color    : COLOR0;
    float4 weights  : BLENDWEIGHT0;
};

struct VSOutput
{
    float4 positionCS     : SV_POSITION;
    float4 currPositionCS : TEXCOORD0;
    float4 prevPositionCS : TEXCOORD1;
    float3 normalWS       : NORMAL;
    float3 viewPos        : TEXCOORD2;
    float2 uv0            : TEXCOORD3;
    float2 uv1            : TEXCOORD4;
    float4 vertexColor    : COLOR0;
};

struct GBufferOutput
{
    float4 rt0AlbedoMetallic   : SV_TARGET0; // RGB: Albedo, A: Metallic
    float4 rt1NormalRoughness  : SV_TARGET1; // RG: Octahedral Normal, B: Roughness, A: MaterialFlags
    float4 rt2EmissiveAo       : SV_TARGET2; // RGB: Emissive HDR, A: Ambient Occlusion
    float2 rt3MotionVectors    : SV_TARGET3; // RG: Subpixel Screen-Space Motion Vectors
};

float2 transformUv(float2 uv, uint slot)
{
    float4 r0 = uUvRow0[slot];
    float4 r1 = uUvRow1[slot];
    return float2(
        uv.x * r0.x + uv.y * r0.y + r0.z + r0.w,
        uv.x * r1.x + uv.y * r1.y + r1.z + r1.w);
}

float2 encodeOctahedralNormal(float3 n)
{
    n /= max(abs(n.x) + abs(n.y) + abs(n.z), 1e-6);
    if (n.z < 0.0)
    {
        float2 signNotZero = float2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
        n.xy = (1.0 - abs(n.yx)) * signNotZero;
    }
    return n.xy * 0.5 + 0.5;
}

void applySkinning(float3 inPos, float3 inNorm, float4 weights, uint jointCount, out float3 outPos, out float3 outNorm)
{
    if (jointCount == 0u)
    {
        outPos = inPos;
        outNorm = inNorm;
        return;
    }

    float4 r0 = 0.0;
    float4 r1 = 0.0;
    float4 r2 = 0.0;
    float totalW = 0.0;
    bool packedIndices = (weights.x >= 1.0 || weights.y >= 1.0 || weights.z >= 1.0 || weights.w >= 1.0);

    [unroll]
    for (uint i = 0u; i < 4u; ++i)
    {
        float raw = weights[i];
        uint jIdx = i;
        float w = raw;
        if (packedIndices)
        {
            jIdx = min((uint)max(floor(raw), 0.0), jointCount - 1u);
            w = frac(raw);
            if (w <= 1e-5 && raw >= 1.0 && i == 0u)
                w = 1.0;
        }
        else if (jIdx >= jointCount)
        {
            jIdx = jointCount - 1u;
        }

        if (w > 0.0)
        {
            uint baseRow = jIdx * 3u;
            r0 += uSkinPaletteRows[baseRow + 0u] * w;
            r1 += uSkinPaletteRows[baseRow + 1u] * w;
            r2 += uSkinPaletteRows[baseRow + 2u] * w;
            totalW += w;
        }
    }

    if (totalW > 1e-5)
    {
        float invW = 1.0 / totalW;
        r0 *= invW;
        r1 *= invW;
        r2 *= invW;
        float4 p4 = float4(inPos, 1.0);
        outPos = float3(dot(r0, p4), dot(r1, p4), dot(r2, p4));
        float3 n3 = float3(dot(r0.xyz, inNorm), dot(r1.xyz, inNorm), dot(r2.xyz, inNorm));
        outNorm = normalize(n3 + float3(0.0, 0.0, 1e-6));
    }
    else
    {
        outPos = inPos;
        outNorm = inNorm;
    }
}

VSOutput VSMain(VSInput input)
{
    VSOutput o;
    uint jointCount = (uint)max(uMultiSrvAndSkinParams.w + 0.5, 0.0);
    float3 localPos;
    float3 localNorm;
    applySkinning(input.position, input.normal, input.weights, jointCount, localPos, localNorm);

    float4 pos4 = float4(localPos, 1.0);
    o.positionCS = mul(uModelViewProjection, pos4);
    o.currPositionCS = o.positionCS;
    o.prevPositionCS = mul(uPrevModelViewProjection, pos4);
    o.viewPos = mul(uModelView, pos4).xyz;

    float3 n;
    n.x = dot(uNormalRow0.xyz, localNorm);
    n.y = dot(uNormalRow1.xyz, localNorm);
    n.z = dot(uNormalRow2.xyz, localNorm);
    o.normalWS = normalize(n + float3(0.0, 0.0, 1e-6));

    o.uv0 = transformUv(input.uv, 0u);
    o.uv1 = transformUv(input.uv, 1u);
    o.vertexColor = input.color;
    return o;
}

GBufferOutput PSMain(VSOutput input)
{
    GBufferOutput outGB;

    float4 baseSample = tBaseColor.Sample(sAnisoWrap, input.uv0);
    float4 baseColor = baseSample * uBaseColorFactor * input.vertexColor;

    float alphaCutoff = uEmissiveAndCutoff.w;
    if (alphaCutoff > 0.0 && baseColor.a < alphaCutoff)
        discard;

    uint slotCount = (uint)max(uMultiSrvAndSkinParams.x + 0.5, 1.0);
    float3 N = normalize(input.normalWS);
    if (slotCount >= 2u)
    {
        float3 tNorm = tNormalMap.Sample(sAnisoWrap, input.uv1).xyz * 2.0 - 1.0;
        tNorm.xy *= max(uMultiSrvAndSkinParams.y, 0.0);
        float3 up = abs(N.z) < 0.999 ? float3(0.0, 0.0, 1.0) : float3(1.0, 0.0, 0.0);
        float3 T = normalize(cross(up, N));
        float3 B = cross(N, T);
        N = normalize(T * tNorm.x + B * tNorm.y + N * max(tNorm.z, 1e-3));
    }

    float metallic = saturate(uPbrAndMaterialParams.x);
    float roughness = clamp(uPbrAndMaterialParams.y, 0.04, 1.0);
    float ao = 1.0;
    if (slotCount >= 3u)
    {
        float4 orm = tMetallicRoughness.Sample(sAnisoWrap, input.uv0);
        ao = lerp(1.0, orm.r, saturate(uMultiSrvAndSkinParams.z));
        roughness = clamp(roughness * orm.g, 0.04, 1.0);
        metallic = saturate(metallic * orm.b);
    }

    float3 emissive = uEmissiveAndCutoff.rgb;
    if (slotCount >= 4u)
    {
        emissive += tEmissiveMap.Sample(sAnisoWrap, input.uv0).rgb;
    }

    float2 currUv = (input.currPositionCS.xy / max(input.currPositionCS.w, 1e-6)) * float2(0.5, -0.5) + 0.5;
    float2 prevUv = (input.prevPositionCS.xy / max(input.prevPositionCS.w, 1e-6)) * float2(0.5, -0.5) + 0.5;
    float2 currUnjittered = currUv - uCameraJitterAndResolution.xy;
    float2 prevUnjittered = prevUv - uCameraJitterAndResolution.zw;
    float2 motionVec = currUnjittered - prevUnjittered;

    outGB.rt0AlbedoMetallic = float4(saturate(baseColor.rgb), metallic);
    outGB.rt1NormalRoughness = float4(encodeOctahedralNormal(N), roughness, saturate(uPbrAndMaterialParams.z / 16.0));
    outGB.rt2EmissiveAo = float4(max(emissive, 0.0), ao);
    outGB.rt3MotionVectors = motionVec;
    return outGB;
}
