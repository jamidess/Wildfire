// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// ============================================================================
// Firedodo Native D3D12 — Avatar Skin (Pre-Integrated SSS), Anisotropic Hair &
// Eyelash G-Buffer Uber-Shader
// ============================================================================

cbuffer AvatarSurfaceConstants : register(b0)
{
    row_major float4x4 uModelViewProjection;
    row_major float4x4 uPrevModelViewProjection;
    row_major float4x4 uModelView;
    float4 uNormalRow0;
    float4 uNormalRow1;
    float4 uNormalRow2;
    float4 uBaseColorFactor;
    float4 uSssAndHairParams;    // x = sssStrength, y = hairAnisotropy, z = shiftPrimary, w = shiftSecondary
    float4 uSssFalloffColor;     // rgb = dermal scatter tint, w = alphaCutoff
    float4 uSunDirAndSurfaceKind; // xyz = sunDir, w = surfaceKind (0=Skin, 1=Hair, 2=Eyelash/Eye)
};

Texture2D<float4> tAlbedoTex : register(t0);
Texture2D<float4> tNormalTex : register(t1);
Texture2D<float4> tOrmOrFlow : register(t2);

SamplerState sAvatarSampler : register(s0);

struct VSInput
{
    float3 currPosition : POSITION0;
    float3 prevPosition : POSITION1;
    float3 normal       : NORMAL;
    float2 uv           : TEXCOORD0;
    float4 color        : COLOR0;
};

struct VSOutput
{
    float4 positionCS     : SV_POSITION;
    float4 currPositionCS : TEXCOORD0;
    float4 prevPositionCS : TEXCOORD1;
    float3 normalV        : NORMAL;
    float3 viewPos        : TEXCOORD2;
    float2 uv             : TEXCOORD3;
    float4 color          : COLOR0;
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

float kajiyaKayStrandSpec(float3 T, float3 V, float3 L, float exponent)
{
    float3 H = normalize(L + V);
    float dotTH = dot(T, H);
    float sinTH = sqrt(max(1.0 - dotTH * dotTH, 0.0));
    float dirAtten = smoothstep(-1.0, 0.0, dotTH);
    return dirAtten * pow(sinTH, exponent);
}

VSOutput VSMain(VSInput input)
{
    VSOutput o;
    o.positionCS = mul(uModelViewProjection, float4(input.currPosition, 1.0));
    o.currPositionCS = o.positionCS;
    o.prevPositionCS = mul(uPrevModelViewProjection, float4(input.prevPosition, 1.0));
    o.viewPos = mul(uModelView, float4(input.currPosition, 1.0)).xyz;

    float3 n;
    n.x = dot(uNormalRow0.xyz, input.normal);
    n.y = dot(uNormalRow1.xyz, input.normal);
    n.z = dot(uNormalRow2.xyz, input.normal);
    o.normalV = normalize(n + float3(0.0, 0.0, 1e-6));
    o.uv = input.uv;
    o.color = input.color;
    return o;
}

GBufferOutput PSMain(VSOutput input)
{
    GBufferOutput outGB;

    float4 texColor = tAlbedoTex.Sample(sAvatarSampler, input.uv) * uBaseColorFactor * input.color;
    if (uSssFalloffColor.w > 0.0 && texColor.a < uSssFalloffColor.w)
        discard;

    float3 N = normalize(input.normalV);
    float4 orm = tOrmOrFlow.Sample(sAvatarSampler, input.uv);
    uint surfaceKind = (uint)(uSunDirAndSurfaceKind.w + 0.5);
    float3 L = normalize(uSunDirAndSurfaceKind.xyz);
    float3 V = normalize(-input.viewPos);

    float3 subsurfaceOrSpecGlow = 0.0;
    float roughness = clamp(orm.g, 0.08, 0.95);
    float materialFlag = 0.5; // Skin / SSS flag

    if (surfaceKind == 0u)
    {
        // Pre-Integrated Skin Subsurface Scattering wrap term
        float ndlWrap = saturate((dot(N, L) + 0.45) / 1.45);
        float scatter = smoothstep(0.0, 0.65, ndlWrap) * (1.0 - saturate(dot(N, L)));
        subsurfaceOrSpecGlow = texColor.rgb * uSssFalloffColor.rgb * scatter * saturate(uSssAndHairParams.x);
        materialFlag = 0.5;
    }
    else if (surfaceKind == 1u)
    {
        // Anisotropic Kajiya-Kay dual-lobe hair highlights
        float3 B = normalize(cross(N, float3(1.0, 0.0, 0.0)) + float3(0.0, 1e-4, 0.0));
        float3 T1 = normalize(B + N * uSssAndHairParams.z);
        float3 T2 = normalize(B + N * uSssAndHairParams.w);
        float spec1 = kajiyaKayStrandSpec(T1, V, L, 64.0);
        float spec2 = kajiyaKayStrandSpec(T2, V, L, 24.0) * 0.5;
        subsurfaceOrSpecGlow = (spec1 + spec2 * texColor.rgb) * saturate(uSssAndHairParams.y) * 0.25;
        materialFlag = 0.75;
    }
    else
    {
        materialFlag = 0.85;
    }

    float2 currUv = (input.currPositionCS.xy / max(input.currPositionCS.w, 1e-6)) * float2(0.5, -0.5) + 0.5;
    float2 prevUv = (input.prevPositionCS.xy / max(input.prevPositionCS.w, 1e-6)) * float2(0.5, -0.5) + 0.5;

    outGB.rt0AlbedoMetallic = float4(saturate(texColor.rgb), saturate(orm.b * 0.15));
    outGB.rt1NormalRoughness = float4(encodeOctahedralNormal(N), roughness, materialFlag);
    outGB.rt2EmissiveAo = float4(subsurfaceOrSpecGlow, saturate(orm.r));
    outGB.rt3MotionVectors = currUv - prevUv;
    return outGB;
}
