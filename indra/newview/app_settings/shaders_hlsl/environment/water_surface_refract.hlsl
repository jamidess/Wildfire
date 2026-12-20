// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// ============================================================================
// Firedodo Native D3D12 — Water Surface Gerstner Waves, Beer-Lambert Absorption,
// Screen-Space Refraction & Planar Mirror / Sky Reflection Shader
// ============================================================================

cbuffer WaterSurfaceConstants : register(b0)
{
    row_major float4x4 uModelViewProjection;
    row_major float4x4 uModelMatrix;
    float4 uCameraOriginAndTime;        // xyz = cameraOrigin, w = timeSeconds
    float4 uSunDirAndFresnelBias;       // xyz = sunDir, w = fresnelBias
    float4 uWaterFogColorAndDensity;    // rgb = linearFogColor, w = beerLambertDensity
    float4 uWaveDir0AndAmplitude;       // xy = dir0, z = dir0Speed, w = amp0
    float4 uWaveDir1AndFoamIntensity;   // xy = dir1, z = dir1Speed, w = foamIntensity
    float4 uScreenInvSizeAndWaterZ;     // xy = invScreenSize, z = waterHeightZ, w = refractionDistortion
};

Texture2D<float4> tNormalRippleMap   : register(t0);
Texture2D<float4> tRefractionScene   : register(t1);
Texture2D<float4> tPlanarReflection  : register(t2);
Texture2D<float>  tOpaqueSceneDepth  : register(t3);

SamplerState sRippleWrap  : register(s0);
SamplerState sLinearClamp : register(s1);

struct VSInput
{
    float3 position : POSITION;
    float2 uv       : TEXCOORD0;
};

struct VSOutput
{
    float4 positionCS : SV_POSITION;
    float3 worldPos   : TEXCOORD0;
    float2 uvRipple0  : TEXCOORD1;
    float2 uvRipple1  : TEXCOORD2;
};

VSOutput VSMain(VSInput input)
{
    VSOutput o;
    float3 worldPos = mul(uModelMatrix, float4(input.position, 1.0)).xyz;
    float t = uCameraOriginAndTime.w;

    float phase0 = dot(worldPos.xy, uWaveDir0AndAmplitude.xy) + t * uWaveDir0AndAmplitude.z;
    float phase1 = dot(worldPos.xy, uWaveDir1AndFoamIntensity.xy) + t * uWaveDir1AndFoamIntensity.z;
    worldPos.z += sin(phase0) * uWaveDir0AndAmplitude.w + cos(phase1) * (uWaveDir0AndAmplitude.w * 0.5);

    o.positionCS = mul(uModelViewProjection, float4(worldPos, 1.0));
    o.worldPos = worldPos;
    o.uvRipple0 = worldPos.xy * 0.08 + uWaveDir0AndAmplitude.xy * (t * 0.04);
    o.uvRipple1 = worldPos.xy * 0.19 - uWaveDir1AndFoamIntensity.xy * (t * 0.06);
    return o;
}

float4 PSMain(VSOutput input) : SV_TARGET0
{
    float3 n0 = tNormalRippleMap.Sample(sRippleWrap, input.uvRipple0).xyz * 2.0 - 1.0;
    float3 n1 = tNormalRippleMap.Sample(sRippleWrap, input.uvRipple1).xyz * 2.0 - 1.0;
    float3 N = normalize(float3(n0.xy + n1.xy, max(n0.z * n1.z, 0.25)));

    float2 screenUv = input.positionCS.xy * uScreenInvSizeAndWaterZ.xy;
    float2 distortUv = saturate(screenUv + N.xy * uScreenInvSizeAndWaterZ.w);

    float3 refractColor = tRefractionScene.SampleLevel(sLinearClamp, distortUv, 0.0).rgb;
    float3 reflectColor = tPlanarReflection.SampleLevel(sLinearClamp, distortUv, 0.0).rgb;
    float opaqueDepth = tOpaqueSceneDepth.SampleLevel(sLinearClamp, screenUv, 0.0);

    float3 V = normalize(uCameraOriginAndTime.xyz - input.worldPos);
    float3 L = normalize(uSunDirAndFresnelBias.xyz);
    float3 H = normalize(V + L);

    float NdotV = saturate(dot(N, V));
    float fresnel = saturate(uSunDirAndFresnelBias.w + (1.0 - uSunDirAndFresnelBias.w) * pow(1.0 - NdotV, 5.0));

    float depthThickness = saturate((opaqueDepth - input.positionCS.z) * 25.0);
    float3 transmittance = exp(-max(1.0 - uWaterFogColorAndDensity.rgb, 0.05) * (depthThickness * uWaterFogColorAndDensity.w * 4.0));
    float3 underwaterCol = lerp(uWaterFogColorAndDensity.rgb, refractColor * transmittance, saturate(exp(-depthThickness * uWaterFogColorAndDensity.w)));

    float sunGlint = pow(saturate(dot(N, H)), 256.0) * 6.0;
    float shoreFoam = saturate(1.0 - depthThickness * 4.5) * uWaveDir1AndFoamIntensity.w * saturate(N.x * 2.0 + 0.5);

    float3 surfaceColor = lerp(underwaterCol, reflectColor, fresnel) + sunGlint + shoreFoam;
    return float4(max(surfaceColor, 0.0), 1.0);
}
