// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// ============================================================================
// Firedodo Native D3D12 Cutover 3D Scene, Sky, Water, Shadow & UI Overlay HLSL
// ============================================================================

cbuffer NativeD3D12PassConstants : register(b0)
{
    row_major float4x4 uModelViewProjection;
    row_major float4x4 uModelMatrix;
    float4 uSunDirAndIntensity;
    float4 uCameraOriginAndTime;
    float4 uBaseColorFactor;
    float4 uMaterialParams;
    float4 uTexCoordScaleBias;
};

cbuffer NativeD3D12FrameConstants : register(b1)
{
    row_major float4x4 uShadowViewProj;
    float4 uCsmSplits;
    float4 uShadowParams;
    float4 uAvatarSkinJoints[4];
};

Texture2D<float4> tAlbedoMap : register(t0);
Texture2D<float>  tShadowMap : register(t1);
Texture2D tNormalMap : register(t2);
Texture2D tOrmMap : register(t3);
Texture2D tEmissiveMap : register(t4);
SamplerState sLinearWrap : register(s0);
SamplerState sLinearClamp : register(s1);

struct VSSkyOut
{
    float4 positionCS : SV_Position;
    float2 uv         : TEXCOORD0;
};

VSSkyOut VSSkyMain(uint vertexId : SV_VertexID)
{
    VSSkyOut o;
    o.uv = float2((vertexId << 1) & 2, vertexId & 2);
    o.positionCS = float4(o.uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f), 1.0f, 1.0f);
    return o;
}

float3 acesFilmic(float3 x)
{
    const float a = 2.51f;
    const float b = 0.03f;
    const float c = 2.43f;
    const float d = 0.59f;
    const float e = 0.14f;
    return saturate((x * (a * x + b)) / (x * (c * x + d) + e));
}

float skyHash21(float2 p)
{
    float3 p3 = frac(float3(p.xyx) * 0.1031f);
    p3 += dot(p3, p3.yzx + 33.33f);
    return frac((p3.x + p3.y) * p3.z);
}

float skyValueNoise(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    float2 u = f * f * (3.0f - 2.0f * f);
    float a = skyHash21(i);
    float b = skyHash21(i + float2(1.0f, 0.0f));
    float c = skyHash21(i + float2(0.0f, 1.0f));
    float d = skyHash21(i + float2(1.0f, 1.0f));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float skyFbm4(float2 p)
{
    float v = 0.0f;
    float amp = 0.5f;
    float2x2 rot = float2x2(0.80f, -0.60f, 0.60f, 0.80f);
    [unroll]
    for (int i = 0; i < 4; ++i)
    {
        v += amp * skyValueNoise(p);
        p = mul(rot, p) * 2.02f + float2(17.1f, 31.7f);
        amp *= 0.5f;
    }
    return v;
}

float4 PSSkyMain(VSSkyOut input) : SV_Target0
{
    float2 ndc = float2(input.uv.x * 2.0f - 1.0f, 1.0f - input.uv.y * 2.0f);
    float4 farClip = mul(uModelViewProjection, float4(ndc.x, ndc.y, 1.0f, 1.0f));
    float3 viewDir = normalize(farClip.xyz / max(abs(farClip.w), 1e-5f));
    float3 sunDir = normalize(uSunDirAndIntensity.xyz);
    float zenith = saturate(viewDir.z * 0.85f + 0.15f);
    float3 zenithCol = float3(0.10f, 0.24f, 0.52f);
    float3 horizonCol = float3(0.46f, 0.64f, 0.84f);
    float3 groundCol = float3(0.18f, 0.22f, 0.27f);
    float3 sky = lerp(horizonCol, zenithCol, pow(zenith, 0.65f));
    if (viewDir.z < 0.0f)
    {
        sky = lerp(horizonCol, groundCol, saturate(-viewDir.z * 2.5f));
    }
    float cosTheta = dot(viewDir, sunDir);
    float mie = pow(saturate(cosTheta), 12.0f) * 0.35f + pow(saturate(cosTheta), 256.0f) * 1.65f;
    sky += float3(1.0f, 0.90f, 0.72f) * mie * max(uSunDirAndIntensity.w, 0.5f);

    if (viewDir.z > 0.03f)
    {
        float t = uCameraOriginAndTime.w;
        float2 cloudPlaneUv = (viewDir.xy / (viewDir.z + 0.18f)) * 4.2f + float2(input.uv.x * 3.5f + t * 0.025f, input.uv.y * 2.5f + t * 0.015f);
        float nBase = skyFbm4(cloudPlaneUv);
        float nDetail = skyFbm4(cloudPlaneUv * 2.35f + float2(4.7f - t * 0.03f, 9.2f));
        float cloudSignal = nBase * 0.70f + nDetail * 0.30f;
        float cloudDensity = smoothstep(0.38f, 0.62f, cloudSignal);
        float horizonFade = smoothstep(0.03f, 0.20f, viewDir.z);
        float cloudAlpha = cloudDensity * horizonFade * 0.78f;
        float sunLining = pow(saturate(cosTheta * 0.5f + 0.5f), 3.0f);
        float3 cloudShadowCol = float3(0.28f, 0.46f, 0.78f);
        float3 cloudLitCol = float3(0.76f, 0.90f, 1.12f) + float3(0.08f, 0.10f, 0.14f) * sunLining;
        float3 cloudCol = lerp(cloudShadowCol, cloudLitCol, saturate((cloudSignal - 0.36f) * 2.8f));
        sky = lerp(sky, cloudCol, cloudAlpha);
    }

    float3 mapped = pow(acesFilmic(sky), 1.0f / 2.2f);
    return float4(mapped, 1.0f);
}

struct VS3DIn
{
    float3 position : POSITION;
    float3 normal   : NORMAL;
    float2 uv       : TEXCOORD0;
    float4 color    : COLOR0;
    float4 weights  : BLENDWEIGHT0;
};

struct VS3DOut
{
    float4 positionCS   : SV_Position;
    float3 worldCamRel  : TEXCOORD0;
    float3 normalWS     : TEXCOORD1;
    float2 uv           : TEXCOORD2;
    float4 color        : COLOR0;
    float4 shadowPosCS  : TEXCOORD3;
};

float3 applyAvatarGpuSkinning(float3 localPos, float4 weights, float skinEnable)
{
    float wSum = weights.x + weights.y + weights.z + weights.w;
    if (skinEnable < 0.5f || wSum < 1e-4f)
    {
        return localPos;
    }
    float4 w = weights / wSum;
    float3 offset =
        uAvatarSkinJoints[0].xyz * w.x +
        uAvatarSkinJoints[1].xyz * w.y +
        uAvatarSkinJoints[2].xyz * w.z +
        uAvatarSkinJoints[3].xyz * w.w;
    return localPos + offset;
}

float4 VSShadowMain(VS3DIn input) : SV_Position
{
    float3 skinnedPos = applyAvatarGpuSkinning(input.position, input.weights, uMaterialParams.w);
    return mul(uModelViewProjection, float4(skinnedPos, 1.0f));
}

VS3DOut VSLitMeshMain(VS3DIn input)
{
    VS3DOut o;
    float3 skinnedPos = applyAvatarGpuSkinning(input.position, input.weights, uMaterialParams.w);
    float4 worldPos = mul(uModelMatrix, float4(skinnedPos, 1.0f));
    o.positionCS = mul(uModelViewProjection, float4(skinnedPos, 1.0f));
    o.worldCamRel = worldPos.xyz;
    float3 nWS = mul((float3x3)uModelMatrix, input.normal);
    float nLen = max(length(nWS), 1e-5f);
    o.normalWS = nWS / nLen;
    o.uv = input.uv * uTexCoordScaleBias.xy;
    o.color = input.color;
    o.shadowPosCS = mul(uShadowViewProj, float4(worldPos.xyz, 1.0f));
    return o;
}

float computeDirectionalShadowFactor(float4 shadowPosCS, float NdotL)
{
    if (uShadowParams.x < 0.5f)
    {
        return 1.0f;
    }
    float3 proj = shadowPosCS.xyz / max(abs(shadowPosCS.w), 1e-5f);
    float2 shadowUv = float2(proj.x * 0.5f + 0.5f, 0.5f - proj.y * 0.5f);
    if (shadowUv.x < 0.01f || shadowUv.x > 0.99f ||
        shadowUv.y < 0.01f || shadowUv.y > 0.99f ||
        proj.z <= 0.0f || proj.z >= 1.0f)
    {
        return 1.0f;
    }
    float bias = max(0.0025f * (1.0f - NdotL), 0.0008f);
    int2 baseTexel = int2(shadowUv * 1024.0f);
    float litSum = 0.0f;
    [unroll]
    for (int dy = -1; dy <= 1; ++dy)
    {
        [unroll]
        for (int dx = -1; dx <= 1; ++dx)
        {
            int2 tc = clamp(baseTexel + int2(dx, dy), int2(0, 0), int2(1023, 1023));
            float sampleDepth = tShadowMap.Load(int3(tc, 0));
            litSum += (proj.z - bias <= sampleDepth) ? 1.0f : 0.0f;
        }
    }
    float pcf = litSum * (1.0f / 9.0f);
    return lerp(1.0f, pcf, saturate(uShadowParams.z));
}

float4 PSLitMeshMain(VS3DOut input) : SV_Target0
{
    float2 baseUv = input.uv;
    float4 texColor = tAlbedoMap.Sample(sLinearWrap, baseUv);
    float3 dPosDx = ddx(input.worldCamRel);
    float3 dPosDy = ddy(input.worldCamRel);
    float2 dUvDx = ddx(baseUv);
    float2 dUvDy = ddy(baseUv);
    uint matFlags = (uint)(uTexCoordScaleBias.w + 0.5f);
    float alphaCutoff = uTexCoordScaleBias.z;
    float3 baseRgb = texColor.rgb * input.color.rgb * uBaseColorFactor.rgb;
    float vertexAndFactorAlpha = input.color.a * uBaseColorFactor.a;
    // In opaque mode (alphaCutoff <= 0.0f), ignore texColor.a because SL opaque textures may store emissive/glossiness in alpha!
    float baseAlpha = (alphaCutoff > 0.0f) ? (texColor.a * vertexAndFactorAlpha) : vertexAndFactorAlpha;
    if (alphaCutoff > 0.0f)
    {
        clip(baseAlpha - alphaCutoff);
    }
    if ((matFlags & 64u) != 0u && baseAlpha >= 0.55f)
    {
        discard;
    }
    // For opaque (0) and alpha-mask cutout, output alpha = 1.0; for alpha-blend ((matFlags & 16u) != 0u or 0 < alphaCutoff < 0.02f), output saturate(baseAlpha):
    float outAlpha = ((matFlags & 16u) != 0u || (alphaCutoff > 0.0f && alphaCutoff < 0.02f)) ? saturate(baseAlpha) : 1.0f;

    float3 albedo = saturate(baseRgb);
    float3 N = normalize(input.normalWS);
    float3 V = normalize(-input.worldCamRel);
    if (dot(N, V) < 0.0f)
    {
        N = -N;
    }
    if ((matFlags & 1u) != 0u)
    {
        float3 nSample = tNormalMap.Sample(sLinearWrap, baseUv).xyz * 2.0f - 1.0f;
        float3 dp2perp = cross(dPosDy, N);
        float3 dp1perp = cross(N, dPosDx);
        float3 T = dp2perp * dUvDx.x + dp1perp * dUvDy.x;
        float3 B = dp2perp * dUvDx.y + dp1perp * dUvDy.y;
        float invMax = rsqrt(max(dot(T, T), max(dot(B, B), 1e-8f)));
        float3 perturbedN = N * nSample.z + (T * nSample.x + B * nSample.y) * invMax;
        if (dot(perturbedN, perturbedN) > 1e-6f)
        {
            N = normalize(perturbedN);
        }
    }

    float3 L = normalize(uSunDirAndIntensity.xyz);
    float3 H = normalize(L + V);
    float NdotL = saturate(dot(N, L));
    float NdotV = max(dot(N, V), 1e-4f);
    float NdotH = saturate(dot(N, H));

    float roughness = clamp(uMaterialParams.x, 0.06f, 1.0f);
    float metallic = saturate(uMaterialParams.y);
    float emissiveBoost = max(uMaterialParams.z, 0.0f);
    float aoFactor = 1.0f;
    float3 specTint = float3(1.0f, 1.0f, 1.0f);

    if ((matFlags & 2u) != 0u)
    {
        // glTF 2.0 MetallicRoughness / Occlusion (R = AO, G = Roughness, B = Metallic)
        float4 ormSample = tOrmMap.Sample(sLinearWrap, baseUv);
        aoFactor = lerp(1.0f, ormSample.r, 0.85f);
        roughness = clamp(roughness * ormSample.g, 0.05f, 1.0f);
        metallic = saturate(metallic * ormSample.b);
    }
    else if ((matFlags & 8u) != 0u)
    {
        // Second Life Legacy Specular Map (RGB = specular tint, A = glossiness / env mask)
        float4 specSample = tOrmMap.Sample(sLinearWrap, baseUv);
        specTint = lerp(float3(1.0f, 1.0f, 1.0f), specSample.rgb, 0.75f);
        roughness = clamp(roughness * (1.0f - specSample.a * 0.45f), 0.06f, 1.0f);
    }

    float3 emissiveTexRgb = albedo * emissiveBoost;
    if ((matFlags & 4u) != 0u)
    {
        float3 emSample = tEmissiveMap.Sample(sLinearWrap, baseUv).rgb;
        emissiveTexRgb = emSample * max(emissiveBoost, 1.0f);
    }

    float3 F0 = lerp(float3(0.03f, 0.03f, 0.03f) * specTint, albedo, metallic);
    float specPower = exp2(8.0f * (1.0f - roughness) + 1.0f);
    float3 spec = F0 * ((specPower + 2.0f) * 0.04f) * pow(NdotH, specPower) * NdotL;

    float shadowVis = computeDirectionalShadowFactor(input.shadowPosCS, NdotL);
    float hemi = saturate(N.z * 0.5f + 0.5f);
    float3 groundAmbient = float3(0.42f, 0.40f, 0.38f);
    float3 skyAmbient = float3(0.50f, 0.51f, 0.53f);
    float3 skyAmb = lerp(groundAmbient, skyAmbient, hemi) * aoFactor;
    float3 sunColor = float3(0.42f, 0.41f, 0.39f) * shadowVis;

    float3 lit = albedo * (skyAmb + sunColor * NdotL * (1.0f - metallic * 0.5f)) + spec * sunColor + emissiveTexRgb;
    if (emissiveBoost > 0.5f)
    {
        lit = max(lit, albedo);
    }
    float dist = length(input.worldCamRel);
    float fogDist = max(dist - 160.0f, 0.0f);
    float fogFactor = saturate(1.0f - exp(-fogDist * 0.0020f));
    float3 horizonFog = float3(0.58f, 0.64f, 0.72f);
    if (emissiveBoost <= 0.5f && uMaterialParams.w <= 0.5f)
    {
        lit = lerp(lit, horizonFog, fogFactor * 0.12f);
    }

    float3 mapped = saturate(lit);
    return float4(mapped, outAlpha);
}

float4 PSWaterMain(VS3DOut input) : SV_Target0
{
    float t = uCameraOriginAndTime.w;
    float2 worldXY = input.worldCamRel.xy + uCameraOriginAndTime.xy;
    float2 waveUv0 = worldXY * 0.045f + float2(t * 0.032f, t * 0.021f);
    float2 waveUv1 = worldXY * 0.095f - float2(t * 0.026f, t * 0.039f);
    float2 waveUv2 = worldXY * 0.210f + float2(-t * 0.041f, t * 0.028f);

    float3 n0 = tAlbedoMap.Sample(sLinearWrap, waveUv0).rgb * 2.0f - 1.0f;
    float3 n1 = tAlbedoMap.Sample(sLinearWrap, waveUv1).rgb * 2.0f - 1.0f;
    float3 n2 = tAlbedoMap.Sample(sLinearWrap, waveUv2).rgb * 2.0f - 1.0f;
    uint matFlags = (uint)(uTexCoordScaleBias.w + 0.5f);
    if ((matFlags & 1u) != 0u)
    {
        float3 nm0 = tNormalMap.Sample(sLinearWrap, waveUv0).rgb * 2.0f - 1.0f;
        float3 nm1 = tNormalMap.Sample(sLinearWrap, waveUv1).rgb * 2.0f - 1.0f;
        n0 = lerp(n0, nm0, 0.65f);
        n1 = lerp(n1, nm1, 0.65f);
    }

    float dist = length(input.worldCamRel);
    float waveFade = saturate(1.0f - dist * 0.0012f);
    float2 rippleXY = (n0.xy * 0.45f + n1.xy * 0.35f + n2.xy * 0.20f) * (0.18f + 0.32f * waveFade);
    float3 N = normalize(float3(rippleXY.x, rippleXY.y, 1.0f));

    float3 V = normalize(-input.worldCamRel);
    float3 L = normalize(uSunDirAndIntensity.xyz);
    float3 H = normalize(L + V);
    float NdotV = saturate(dot(N, V));
    float NdotL = saturate(dot(N, L));

    float fresnel = clamp(0.06f + 0.78f * pow(1.0f - NdotV, 4.0f), 0.06f, 0.84f);
    float depthAbsorb = saturate(1.0f - exp(-dist * 0.016f));

    float3 waterTint = clamp(uBaseColorFactor.rgb, float3(0.02f, 0.08f, 0.14f), float3(0.45f, 0.75f, 0.88f));
    float3 shallowWater = lerp(float3(0.07f, 0.34f, 0.46f), waterTint * 1.35f, 0.55f);
    float3 deepWater = lerp(float3(0.02f, 0.13f, 0.26f), waterTint * 0.65f, 0.60f);
    float3 waterBody = lerp(shallowWater, deepWater, depthAbsorb);

    float3 R = reflect(-V, N);
    float reflZenith = saturate(R.z * 0.85f + 0.15f);
    float3 sunRgb = float3(0.92f, 0.94f, 0.98f);
    float3 skyHorizon = float3(0.46f, 0.62f, 0.82f);
    float3 skyZenith = float3(0.14f, 0.32f, 0.58f);
    float3 skyRefl = lerp(skyHorizon, skyZenith, reflZenith);

    float shadowVis = computeDirectionalShadowFactor(input.shadowPosCS, NdotL);
    float specBroad = pow(saturate(dot(N, H)), 64.0f) * 0.45f * shadowVis;
    float specTight = pow(saturate(dot(N, H)), 384.0f) * 1.65f * shadowVis;
    float3 sunGlint = sunRgb * (specBroad + specTight);

    float3 col = lerp(waterBody, skyRefl, fresnel) + sunGlint;
    float fogFactor = saturate(1.0f - exp(-dist * 0.0014f));
    col = lerp(col, skyHorizon, fogFactor * 0.50f);
    return float4(saturate(col), clamp(0.78f + fresnel * 0.18f, 0.78f, 0.96f));
}

float4 PSUiOverlayMain(VSSkyOut input) : SV_Target0
{
    float4 ui = tAlbedoMap.Sample(sLinearClamp, input.uv);
    if (uMaterialParams.x > 0.5f)
    {
        return float4(ui.rgb, 1.0f);
    }
    return ui;
}
