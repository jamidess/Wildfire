// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// ============================================================================
// Firedodo Native D3D12 — Physical Rayleigh/Mie Sky Atmosphere + Volumetric Clouds
// ============================================================================

cbuffer SkyAtmosphereConstants : register(b0)
{
    row_major float4x4 uInvViewProjection;
    float4 uCameraOriginAndTime;      // xyz = cameraOrigin, w = timeSeconds
    float4 uSunDirAndAngularRadius;   // xyz = normalized sunDir, w = cosSunAngularRadius
    float4 uMoonDirAndPhase;          // xyz = normalized moonDir, w = moonPhaseFactor
    float4 uRayleighScattering;       // rgb = betaR, w = atmosphereHeightKm
    float4 uMieScatteringAndG;        // rgb = betaM, w = mieAnisotropyG
    float4 uCloudCoverageAndWind;     // x = coverage, y = density, z = windOffsetX, w = windOffsetY
    float4 uSkyZenithAndHorizonTint;  // rg = zenithScale, ba = horizonScale
};

Texture2D<float4> tCloudNoiseTex : register(t0);
SamplerState      sCloudWrap     : register(s0);

struct VSOutput
{
    float4 positionCS : SV_POSITION;
    float2 uv         : TEXCOORD0;
};

VSOutput VSMain(uint vertexId : SV_VertexID)
{
    VSOutput o;
    o.uv = float2((vertexId << 1u) & 2u, vertexId & 2u);
    o.positionCS = float4(o.uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.999999, 1.0);
    return o;
}

float rayleighPhase(float cosTheta)
{
    return (3.0 / (16.0 * 3.14159265)) * (1.0 + cosTheta * cosTheta);
}

float hgMiePhase(float cosTheta, float g)
{
    float g2 = g * g;
    float denom = max(1.0 + g2 - 2.0 * g * cosTheta, 1e-4);
    return (1.0 - g2) / (4.0 * 3.14159265 * pow(denom, 1.5));
}

float4 PSMain(VSOutput input) : SV_TARGET0
{
    float4 farClip = float4(input.uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 1.0, 1.0);
    float4 worldH = mul(uInvViewProjection, farClip);
    float3 viewRay = normalize(worldH.xyz / max(worldH.w, 1e-6) - uCameraOriginAndTime.xyz);

    float3 sunDir = normalize(uSunDirAndAngularRadius.xyz);
    float3 moonDir = normalize(uMoonDirAndPhase.xyz);
    float cosSun = dot(viewRay, sunDir);
    float cosMoon = dot(viewRay, moonDir);

    float zenithCos = saturate(viewRay.z);
    float opticalMass = 1.0 / (zenithCos + 0.15 * pow(max(93.885 - acos(zenithCos) * 57.29578, 0.1), -1.253));

    float3 extinction = exp(-(uRayleighScattering.rgb * 0.08 + uMieScatteringAndG.rgb * 0.02) * min(opticalMass, 16.0));
    float pR = rayleighPhase(cosSun);
    float pM = hgMiePhase(cosSun, clamp(uMieScatteringAndG.w, -0.95, 0.95));

    float sunElevation = saturate(sunDir.z + 0.15);
    float3 inscatter = (uRayleighScattering.rgb * pR + uMieScatteringAndG.rgb * pM) * (1.0 - extinction) * (4.5 * sunElevation + 0.15);

    // Sun & Moon discs
    float sunDisc = smoothstep(uSunDirAndAngularRadius.w - 0.0008, uSunDirAndAngularRadius.w + 0.0002, cosSun);
    float moonDisc = smoothstep(0.9994, 0.99985, cosMoon) * saturate(uMoonDirAndPhase.w);
    float3 celestial = sunDisc * float3(18.0, 15.5, 12.5) * extinction + moonDisc * float3(0.45, 0.55, 0.72);

    // Volumetric dual-layer cloud raymarching when looking above horizon
    float3 skyColor = inscatter + celestial;
    if (viewRay.z > 0.01 && uCloudCoverageAndWind.x > 0.01)
    {
        float2 cloudPlaneUv = (viewRay.xy / max(viewRay.z, 0.06)) * 0.12 + uCloudCoverageAndWind.zw;
        float4 noise0 = tCloudNoiseTex.SampleLevel(sCloudWrap, cloudPlaneUv, 0.0);
        float4 noise1 = tCloudNoiseTex.SampleLevel(sCloudWrap, cloudPlaneUv * 2.7 + float2(0.37, 0.61), 0.0);
        float fbm = noise0.r * 0.65 + noise1.g * 0.35;
        float cloudAlpha = smoothstep(1.0 - uCloudCoverageAndWind.x, 1.0, fbm) * saturate(uCloudCoverageAndWind.y);
        cloudAlpha *= smoothstep(0.01, 0.15, viewRay.z);

        float sunLit = saturate(0.35 + 0.65 * max(dot(float3(0.0, 0.0, 1.0), sunDir), 0.1));
        float3 cloudColor = lerp(float3(0.28, 0.32, 0.38), float3(1.15, 1.10, 1.02), sunLit) * max(sunElevation, 0.12);
        skyColor = lerp(skyColor, cloudColor, saturate(cloudAlpha));
    }

    return float4(max(skyColor, 0.0), 1.0);
}
