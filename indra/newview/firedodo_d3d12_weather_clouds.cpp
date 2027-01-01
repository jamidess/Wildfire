// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_weather_clouds.cpp
 * @brief Native D3D12 Phase 4: 2D world-space Cloud Coverage Map (SRV 8253u),
 *        one-time GPU-baked 128^3 + 32^3 Perlin-Worley 3D noise textures,
 *        quarter-res volumetric 3D clouds with 4-frame temporal reprojection (SRV 8254u),
 *        and the upload of the land around the camera for the waves (SRV 8255u).
 */

#include "firedodo_d3d12_weather_clouds.h"
#include "firedodo_d3d12_kept_surfaces_internal.h"
#include "firedodo_d3d12_nextgen_targets_internal.h"
#include "firedodo_d3d12_pso_library_internal.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace firedodo_d3d12_cutover
{
    const char* firedodoGetNativeWeatherCloudMapHlsl() noexcept
    {
        static const char* const kCloudMapHlsl = R"(
cbuffer CloudMapCB : register(b0)
{
    float4 uOriginAndSpan;     // xy=snappedWorldOriginXY, z=spanM (2048), w=timeSec
    float4 uCovAndWind;        // x=coverage[0..1], y=darkness[0..1], zw=windDriftXY (m)
    float4 uFrontGeo;          // xy=frontOriginXY, zw=frontDirXY
    float4 uFrontTiming;       // x=posAlongDir, y=halfWidth, z=frontActive(0/1), w=seedPhase
};

RWTexture2D<float> gCloudMapOut : register(u0);

float cmHash21(float2 p, float period)
{
    float2 q = p - floor(p / period) * period;
    float3 p3 = frac(float3(q.xyx) * 0.1031f);
    p3 += dot(p3, p3.yzx + 33.33f);
    return frac((p3.x + p3.y) * p3.z);
}

float cmValueNoisePeriodic(float2 p, float period)
{
    float2 i = floor(p);
    float2 f = frac(p);
    float2 u = f * f * (3.0f - 2.0f * f);
    float a = cmHash21(i + float2(0.0f, 0.0f), period);
    float b = cmHash21(i + float2(1.0f, 0.0f), period);
    float c = cmHash21(i + float2(0.0f, 1.0f), period);
    float d = cmHash21(i + float2(1.0f, 1.0f), period);
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float cmWorleyPeriodic(float2 p, float period)
{
    float2 i = floor(p);
    float2 f = frac(p);
    float minD = 1.0f;
    [unroll]
    for (int oy = -1; oy <= 1; ++oy)
    {
        [unroll]
        for (int ox = -1; ox <= 1; ++ox)
        {
            float2 cell = i + float2(float(ox), float(oy));
            float h0 = cmHash21(cell, period);
            float h1 = cmHash21(cell + float2(17.0f, 31.0f), period);
            float2 d = float2(float(ox), float(oy)) + float2(h0, h1) - f;
            minD = min(minD, dot(d, d));
        }
    }
    return 1.0f - saturate(sqrt(minD));
}

[numthreads(8, 8, 1)]
void CSWeatherCloudMap2D(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= 256u || dtid.y >= 256u)
    {
        return;
    }
    const float spanM = max(uOriginAndSpan.z, 256.0f);
    const float2 uv = (float2(dtid.xy) + 0.5f) * (1.0f / 256.0f);
    const float2 worldXY = uOriginAndSpan.xy + (uv - 0.5f) * spanM;

    // Seamless 2048m-periodic macro cloud deck advected by monotonically integrated WeatherDirector drift
    const float2 advXY = worldXY - uCovAndWind.zw;
    const float2 macroUv = advXY * (1.0f / 2048.0f);
    const float2 seedOff = float2(uFrontTiming.w * 0.13f, uFrontTiming.w * 0.29f);

    // Subtle periodic domain warp breaks any axis-aligned lattice feel so cloud banks look naturally organic
    const float warpA = cmValueNoisePeriodic((macroUv + seedOff * 0.7f) * 3.0f, 3.0f) - 0.5f;
    const float warpB = cmValueNoisePeriodic((macroUv + seedOff * 1.4f + float2(0.37f, 0.61f)) * 3.0f, 3.0f) - 0.5f;
    const float2 wUv = macroUv + float2(warpA, warpB) * 0.085f;

    const float p1 = cmValueNoisePeriodic((wUv + seedOff) * 4.0f, 4.0f);
    const float p2 = cmValueNoisePeriodic((wUv + seedOff * 1.7f) * 8.0f, 8.0f);
    const float p3 = cmValueNoisePeriodic((wUv + seedOff * 2.3f) * 16.0f, 16.0f);
    const float w1 = cmWorleyPeriodic((wUv + seedOff * 0.5f) * 6.0f, 6.0f);
    const float w2 = cmWorleyPeriodic((wUv + seedOff * 1.1f) * 12.0f, 12.0f);

    const float basePattern = saturate(p1 * 0.40f + p2 * 0.24f + p3 * 0.12f + w1 * 0.17f + w2 * 0.07f);

    float localCov = saturate(uCovAndWind.x);
    if (uFrontTiming.z > 0.5f)
    {
        // Coastal squall front: broad, heavily domain-warped organic storm bank (never a straight corridor or pillar)
        const float2 d = worldXY - uFrontGeo.xy;
        const float proj = dot(d, uFrontGeo.zw);
        const float halfW = max(uFrontTiming.y, 16.0f);
        const float frontWarp = (p1 - 0.5f) * 380.0f + (p2 - 0.5f) * 165.0f + (w1 - 0.5f) * 95.0f;
        const float frontDist = proj - uFrontTiming.x + frontWarp;
        const float leadHalf = max(halfW * 2.8f, 180.0f);
        const float trailHalf = max(halfW * 4.2f, 260.0f);
        const float frontCloud =
            smoothstep(-trailHalf, -trailHalf * 0.18f, frontDist) *
            (1.0f - smoothstep(leadHalf * 0.25f, leadHalf, frontDist));
        const float billowMod = saturate(frontCloud * (0.72f + 0.45f * basePattern));
        localCov = saturate(lerp(min(localCov * 0.55f, 0.38f), max(localCov, 0.94f), billowMod));
    }

    // Smooth coverage remapping so 0.10 = sparse sunny puffs, 0.50 = broken cumulus, 0.95+ = solid overcast
    const float lowEdge = clamp(0.78f - localCov * 0.64f, 0.08f, 0.80f);
    const float highEdge = clamp(lowEdge + lerp(0.32f, 0.16f, localCov), lowEdge + 0.05f, 0.98f);
    float outCov = smoothstep(lowEdge, highEdge, basePattern);
    if (localCov > 0.85f)
    {
        const float overcastFloor = smoothstep(0.85f, 1.0f, localCov) * 0.72f;
        outCov = max(outCov, overcastFloor * (0.75f + 0.25f * basePattern));
    }
    if (localCov <= 0.01f)
    {
        outCov = 0.0f;
    }
    gCloudMapOut[dtid.xy] = saturate(outCov);
}
)";
        return kCloudMapHlsl;
    }

    const char* firedodoGetNativeWeatherCloudNoiseBakeHlsl() noexcept
    {
        static const char* const kNoiseBakeHlsl = R"(
cbuffer CloudNoiseBakeCB : register(b0)
{
    uint uDim;
    uint uBakeMode; // 0 = 128^3 shape noise (u0), 1 = 32^3 detail erosion noise (u1)
    uint uPad0;
    uint uPad1;
};

RWTexture3D<unorm float4> gShapeNoiseOut  : register(u0);
RWTexture3D<unorm float4> gDetailNoiseOut : register(u1);

float3 nbHash33(float3 p, float period)
{
    float3 q = p - floor(p / period) * period;
    q = frac(q * float3(0.1031f, 0.1030f, 0.0973f));
    q += dot(q, q.yxz + 33.33f);
    return frac((q.xxy + q.yxx) * q.zyx);
}

float nbGradNoise3D(float3 uvw, float period)
{
    float3 p = uvw * period;
    float3 i = floor(p);
    float3 f = frac(p);
    float3 u = f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f);

    float n000 = dot(nbHash33(i + float3(0, 0, 0), period) * 2.0f - 1.0f, f - float3(0, 0, 0));
    float n100 = dot(nbHash33(i + float3(1, 0, 0), period) * 2.0f - 1.0f, f - float3(1, 0, 0));
    float n010 = dot(nbHash33(i + float3(0, 1, 0), period) * 2.0f - 1.0f, f - float3(0, 1, 0));
    float n110 = dot(nbHash33(i + float3(1, 1, 0), period) * 2.0f - 1.0f, f - float3(1, 1, 0));
    float n001 = dot(nbHash33(i + float3(0, 0, 1), period) * 2.0f - 1.0f, f - float3(0, 0, 1));
    float n101 = dot(nbHash33(i + float3(1, 0, 1), period) * 2.0f - 1.0f, f - float3(1, 0, 1));
    float n011 = dot(nbHash33(i + float3(0, 1, 1), period) * 2.0f - 1.0f, f - float3(0, 1, 1));
    float n111 = dot(nbHash33(i + float3(1, 1, 1), period) * 2.0f - 1.0f, f - float3(1, 1, 1));

    float nx00 = lerp(n000, n100, u.x);
    float nx10 = lerp(n010, n110, u.x);
    float nx01 = lerp(n001, n101, u.x);
    float nx11 = lerp(n011, n111, u.x);
    float nxy0 = lerp(nx00, nx10, u.y);
    float nxy1 = lerp(nx01, nx11, u.y);
    return saturate(lerp(nxy0, nxy1, u.z) * 0.5f + 0.5f);
}

float nbWorley3D(float3 uvw, float period)
{
    float3 p = uvw * period;
    float3 i = floor(p);
    float3 f = frac(p);
    float minD2 = 1.0f;
    [loop]
    for (int oz = -1; oz <= 1; ++oz)
    {
        for (int oy = -1; oy <= 1; ++oy)
        {
            for (int ox = -1; ox <= 1; ++ox)
            {
                float3 off = float3(float(ox), float(oy), float(oz));
                float3 pt = nbHash33(i + off, period);
                float3 d = off + pt - f;
                minD2 = min(minD2, dot(d, d));
            }
        }
    }
    return 1.0f - saturate(sqrt(minD2));
}

float nbRemap(float v, float lo0, float hi0, float lo1, float hi1)
{
    return lo1 + ((v - lo0) / max(hi0 - lo0, 1e-4f)) * (hi1 - lo1);
}

[numthreads(4, 4, 4)]
void CSWeatherBakeCloudNoise3D(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= uDim || dtid.y >= uDim || dtid.z >= uDim)
    {
        return;
    }
    const float3 uvw = (float3(dtid) + 0.5f) / float(uDim);
    if (uBakeMode == 0u)
    {
        const float pFbm =
            nbGradNoise3D(uvw, 4.0f) * 0.53f +
            nbGradNoise3D(uvw, 8.0f) * 0.27f +
            nbGradNoise3D(uvw, 16.0f) * 0.13f +
            nbGradNoise3D(uvw, 32.0f) * 0.07f;
        const float w4  = nbWorley3D(uvw, 4.0f);
        const float w8  = nbWorley3D(uvw, 8.0f);
        const float w16 = nbWorley3D(uvw, 16.0f);
        const float wFbm = w4 * 0.625f + w8 * 0.25f + w16 * 0.125f;
        const float pShaped = saturate((pFbm - 0.16f) * 1.48f);
        const float perlinWorley = saturate(nbRemap(pShaped, 0.0f, 1.0f, wFbm * 0.34f, 1.0f));
        gShapeNoiseOut[dtid] = float4(perlinWorley, w4, w8, w16);
    }
    else
    {
        const float w4  = nbWorley3D(uvw, 4.0f);
        const float w8  = nbWorley3D(uvw, 8.0f);
        const float w16 = nbWorley3D(uvw, 16.0f);
        gDetailNoiseOut[dtid] = float4(w4, w8, w16, 1.0f);
    }
}
)";
        return kNoiseBakeHlsl;
    }

    const char* firedodoGetNativeWeatherVolCloudsHlsl() noexcept
    {
        static const std::string kVolCloudsHlsl = std::string(R"(
cbuffer VolCloudsCB : register(b0)
{
    row_major float4x4 uInvViewProj;
    row_major float4x4 uPrevViewProjForCurrCamRel;
    float4 uCamOriginAndTime;         // xyz=camWorldPos, w=weatherTimeSec
    float4 uSunDirAndVis;             // xyz=sunDir, w=sunVis [0..1]
    float4 uSunColorAndSkyScale;      // rgb=linearSunRgb, w=skyHdrScale
    float4 uSkyHorizonAndCloudCov;    // rgb=linearHorizonRgb, w=cloudCoverage [0..1]
    float4 uSkyZenithAndCloudDark;    // rgb=linearZenithRgb, w=cloudDarkness [0..1]
    float4 uCloudColorAndBlend;       // rgb=linearCloudTint, w=volCloudsBlend [0..1]
    float4 uCloudMapOriginAndInvSpan; // xy=cloudMapOriginXY, z=invSpan(1/2048), w=cloudMapValid
    float4 uWindDriftAndSlab;         // xy=windDriftXY(m), z=cloudBottomZ(m), w=cloudTopZ(m)
    float4 uLightningParams;          // x=flashIntensity[0..1], yz=boltDirXY, w=farZ
    float4 uPrevCamDeltaAndPad;       // xyz=prevCamDelta, w=unused
    uint4  uDims;                     // x=fullW, y=fullH, z=qW, w=qH
    uint4  uFrameAndFlags;            // x=frameIdx, y=flags(bit0=revZ, bit1=histValid, bit2=hasReactive, bit3=hasAlphaOptDepth, bit4=hasPreAlphaHdr), zw=pad
    float4 uDeck;                     // rgb=light on white things below closed clouds (linear), w=how closed they are (WeatherDaylight)
};

Texture2D<float>    gCloudMap2D     : register(t0);
Texture3D<float4>   gShapeNoise3D   : register(t1);
Texture3D<float4>   gDetailNoise3D  : register(t2);
Texture2D<float>    gSceneDepth     : register(t3);
Texture2D<float4>   gPrevCloudsHist : register(t4);
RWTexture2D<float4> gCurrCloudsOut  : register(u0);

Texture2D<float4>   gVolCloudsSrv      : register(t5);
Texture2D<float>    gSceneDepthComp    : register(t6);
Texture2D<float>    gReactiveMaskComp  : register(t7);
Texture2D<uint>     gAlphaOptDepthComp : register(t8);
Texture2D<float4>   gPreAlphaHdrComp   : register(t9);
RWTexture2D<float4> gWorldHdrUav       : register(u1);

SamplerState sLinearWrap  : register(s0);
SamplerState sLinearClamp : register(s1);

bool vcIsSkyDepth(float rawD)
{
    return ((uFrameAndFlags.y & 1u) != 0u) ? (rawD <= 1e-5f) : (rawD >= 0.9999f);
}

float3 vcReconstructCamRel(float2 uv, float rawD)
{
    const float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    const float4 h = mul(uInvViewProj, float4(ndc, rawD, 1.0f));
    const float invW = (abs(h.w) > 1e-7f) ? rcp(h.w) : 1e7f;
    return h.xyz * invW;
}

float vcInterleavedNoise(uint2 px, uint frameIdx)
{
    const float2 p = float2(px) + float2(float(frameIdx & 15u) * 5.588238f, float((frameIdx * 3u) & 15u) * 3.173913f);
    return frac(52.9829189f * frac(dot(p, float2(0.06711056f, 0.00583715f))));
}

float vcRemap(float v, float lo0, float hi0, float lo1, float hi1)
{
    return lo1 + ((v - lo0) / max(hi0 - lo0, 1e-4f)) * (hi1 - lo1);
}

float vcHenyeyGreenstein(float cosTheta, float g)
{
    const float g2 = g * g;
    return (1.0f - g2) / (4.0f * 3.14159265f * pow(max(1.0f + g2 - 2.0f * g * cosTheta, 0.06f), 1.5f));
}

static const float kCloudEarthRadiusM = 48000.0f;

// Concentric spherical shell altitude above camera (exact match to vcIntersectCloudShell — zero horizon seam!)
float vcShellAltitudeAboveCam(float3 pCamRel)
{
    const float3 fromCenter = pCamRel + float3(0.0f, 0.0f, kCloudEarthRadiusM);
    return length(fromCenter) - kCloudEarthRadiusM;
}

bool vcIntersectSphereLayer(float rayDirZ, float hLayer, out float tNeg, out float tPos)
{
    // Solve t^2 + 2*(R*rayDirZ)*t - hLayer*(2*R + hLayer) = 0 without R^2 cancellation.
    const float b = kCloudEarthRadiusM * rayDirZ;
    const float c = -hLayer * (2.0f * kCloudEarthRadiusM + hLayer);
    const float disc = b * b - c;
    if (disc <= 0.0f)
    {
        tNeg = 0.0f;
        tPos = 0.0f;
        return false;
    }
    const float s = sqrt(disc);
    tNeg = -b - s;
    tPos = -b + s;
    return true;
}

// How much of a cloud so far away [m] is left to see, and how much haze there is in front of it
float vcSeenFrom(float t)
{
    return 1.0f - smoothstep(3200.0f, 6600.0f, t);
}

float vcHaze(float t)
{
    return 0.72f * saturate((t - 2200.0f) * (1.0f / 4200.0f));
}

float vcSampleCloudDensity(float3 pCamRel, float3 camPos, bool useDetail)
{
    const float slabBottom = uWindDriftAndSlab.z;
    const float slabTop = max(uWindDriftAndSlab.w, slabBottom + 40.0f);
    const float hBot = slabBottom - camPos.z;
    const float hTop = slabTop - camPos.z;
    const float shellAlt = vcShellAltitudeAboveCam(pCamRel);
    const float h = (shellAlt - hBot) / max(hTop - hBot, 40.0f);
    if (h <= 0.0f || h >= 1.0f)
    {
        return 0.0f;
    }

    const float2 worldXY = camPos.xy + pCamRel.xy;
    // Read 2D world-space Cloud Coverage Map (synced with ground shadows & coastal front)
    const float2 cmUv = (worldXY - uCloudMapOriginAndInvSpan.xy) * uCloudMapOriginAndInvSpan.z + 0.5f;
    const float cov2D = (uCloudMapOriginAndInvSpan.w > 0.5f)
        ? gCloudMap2D.SampleLevel(sLinearWrap, cmUv, 0.0f)
        : uSkyHorizonAndCloudCov.w;
    if (cov2D <= 0.03f)
    {
        return 0.0f;
    }

    // Cumulus vertical profile: soft flat base, billowing rounded cumulus towers
    const float heightGrad = smoothstep(0.0f, 0.14f, h) * (1.0f - smoothstep(0.55f, 1.0f, h));
    if (heightGrad <= 1e-3f)
    {
        return 0.0f;
    }

    // Exact 2048m-commensurate periods (512m shape, 128m detail) so mod-2048 integrated drift wraps with zero seam!
    const float3 advPos = float3(worldXY - uWindDriftAndSlab.xy, (shellAlt - hBot));
    const float3 shapeUvw = advPos * float3(1.0f / 512.0f, 1.0f / 512.0f, 1.0f / 260.0f);
    const float4 shapeN = gShapeNoise3D.SampleLevel(sLinearWrap, shapeUvw, 0.0f);
    const float worleyFbm = shapeN.g * 0.625f + shapeN.b * 0.25f + shapeN.a * 0.125f;
    // Schneider/Nubis positive erosion threshold preserves fluffy 3D Perlin-Worley cumulus puffs!
    float baseCloud = vcRemap(shapeN.r, (1.0f - worleyFbm) * 0.52f, 1.0f, 0.0f, 1.0f);
    baseCloud = saturate(baseCloud * heightGrad);

    const float covShape = saturate(vcRemap(baseCloud, 1.0f - cov2D * 0.88f, 1.0f, 0.0f, 1.0f)) * cov2D;
    if (covShape <= 1e-3f)
    {
        return 0.0f;
    }

    float finalDens = covShape;
    if (useDetail)
    {
        const float3 detUvw = (advPos + float3(0.0f, 0.0f, -uCamOriginAndTime.w * 1.1f)) * (1.0f / 128.0f);
        const float4 detN = gDetailNoise3D.SampleLevel(sLinearWrap, detUvw, 0.0f);
        const float detFbm = detN.r * 0.625f + detN.g * 0.25f + detN.b * 0.125f;
        const float detMod = lerp(detFbm, 1.0f - detFbm, saturate(h * 2.2f));
        finalDens = saturate(vcRemap(covShape, detMod * 0.42f * lerp(1.0f, 0.55f, h), 1.0f, 0.0f, 1.0f));
    }
    return finalDens * 0.030f;
}
)") + std::string(R"(
[numthreads(8, 8, 1)]
void CSWeatherVolCloudsRaymarch(uint3 dtid : SV_DispatchThreadID)
{
    const uint qW = max(uDims.z, 1u);
    const uint qH = max(uDims.w, 1u);
    if (dtid.x >= qW || dtid.y >= qH)
    {
        return;
    }

    const float2 uv = (float2(dtid.xy) + 0.5f) / float2(float(qW), float(qH));
    const float farD = ((uFrameAndFlags.y & 1u) != 0u) ? 0.003f : 0.997f;
    const float3 farPos = vcReconstructCamRel(uv, farD);
    const float farLenSq = dot(farPos, farPos);
    if (farLenSq <= 1e-6f)
    {
        gCurrCloudsOut[dtid.xy] = float4(0.0f, 0.0f, 0.0f, 1.0f);
        return;
    }
    const float3 rayDir = farPos * rsqrt(farLenSq);
    const float3 camPos = uCamOriginAndTime.xyz;

    // Never clip half-res cloud raymarch to foreground gSceneDepth (trees/palms/masts):
    // keeping gVolCloudsSrv continuous behind alpha foliage completely eliminates bilinear sky outlines!
    // Exact full-res per-pixel sky masking is performed in CSWeatherVolCloudsComposite.
    const float slabBottom = uWindDriftAndSlab.z;
    const float slabTop = max(uWindDriftAndSlab.w, slabBottom + 40.0f);
    const float hBot = slabBottom - camPos.z;
    const float hTop = slabTop - camPos.z;
    const float kMaxCloudDist = 6800.0f;

    float tStart = 0.0f;
    float tEnd = 0.0f;
    float tBotNeg = 0.0f, tBotPos = 0.0f;
    float tTopNeg = 0.0f, tTopPos = 0.0f;
    const bool hitBot = vcIntersectSphereLayer(rayDir.z, hBot, tBotNeg, tBotPos);
    const bool hitTop = vcIntersectSphereLayer(rayDir.z, hTop, tTopNeg, tTopPos);

    if (hBot > 0.0f)
    {
        // Camera below cloud deck (normal ground/ocean/hill view): smooth across rayDir.z == 0!
        if (rayDir.z <= -0.02f || !hitBot || !hitTop)
        {
            gCurrCloudsOut[dtid.xy] = float4(0.0f, 0.0f, 0.0f, 1.0f);
            return;
        }
        tStart = max(0.0f, tBotPos);
        tEnd = min(tTopPos, kMaxCloudDist);
    }
    else if (hTop > 0.0f)
    {
        // Camera inside cloud deck (flying or high skybox)
        tStart = 0.0f;
        tEnd = hitTop ? min(tTopPos, kMaxCloudDist) : kMaxCloudDist;
        if (hitBot && tBotNeg > 0.0f)
        {
            tEnd = min(tEnd, tBotNeg);
        }
    }
    else
    {
        // Camera above cloud deck looking down
        if (!hitTop || tTopNeg <= 0.0f)
        {
            gCurrCloudsOut[dtid.xy] = float4(0.0f, 0.0f, 0.0f, 1.0f);
            return;
        }
        tStart = tTopNeg;
        tEnd = (hitBot && tBotNeg > 0.0f) ? min(tBotNeg, kMaxCloudDist) : min(tTopPos, kMaxCloudDist);
    }

    if (tEnd <= tStart + 2.0f)
    {
        gCurrCloudsOut[dtid.xy] = float4(0.0f, 0.0f, 0.0f, 1.0f);
        return;
    }

    // Smooth horizon elevation fade prevents any harsh horizon band right above the water line
    const float horizonElevFade = (hBot > 0.0f) ? smoothstep(-0.004f, 0.075f, rayDir.z) : 1.0f;
    if (horizonElevFade <= 1e-4f)
    {
        gCurrCloudsOut[dtid.xy] = float4(0.0f, 0.0f, 0.0f, 1.0f);
        return;
    }

    const float3 sunDir = normalize(uSunDirAndVis.xyz);
    const float cosTheta = dot(rayDir, sunDir);
    const float phase = lerp(vcHenyeyGreenstein(cosTheta, 0.72f), vcHenyeyGreenstein(cosTheta, -0.26f), 0.28f);
    const float darkness = saturate(uSkyZenithAndCloudDark.w);
    const float3 sunLight = max(uSunColorAndSkyScale.rgb, 0.0f) * max(uSunDirAndVis.w, 0.08f) * lerp(1.45f, 0.58f, darkness);
    const float3 ambTop = max(uSkyZenithAndCloudDark.rgb, float3(0.015f, 0.02f, 0.03f)) * lerp(1.05f, 0.55f, darkness);
    const float3 ambBot = max(uSkyHorizonAndCloudCov.rgb, float3(0.015f, 0.018f, 0.024f)) * lerp(0.62f, 0.30f, darkness);
    const float3 horizonHazeCol = max(uSkyHorizonAndCloudCov.rgb, float3(0.015f, 0.018f, 0.024f));
    const float3 cloudTint = max(uCloudColorAndBlend.rgb, float3(0.25f, 0.25f, 0.28f));
    const float deckContrast = lerp(0.22f, 0.50f, darkness);

    // Storm sheet-lightning angular glow concentrated near the active bolt bearing
    const float flashInt = saturate(uLightningParams.x);
    float lightningAng = 0.0f;
    if (flashInt > 1e-3f)
    {
        const float2 rHoriz = normalize(rayDir.xy + float2(1e-5f, 0.0f));
        const float align = saturate(dot(rHoriz, uLightningParams.yz) * 0.5f + 0.5f);
        lightningAng = flashInt * (0.38f + 3.40f * pow(align, 5.0f));
    }

    const uint kSteps = 40u;
    const float rayLen = tEnd - tStart;
    const float stepLen = rayLen / float(kSteps);
    const float jitter = vcInterleavedNoise(dtid.xy, uFrameAndFlags.x);

    float3 accumLight = float3(0.0f, 0.0f, 0.0f);
    float transmittance = 1.0f;
    float weightedDist = 0.0f;
    float weightSum = 0.0f;

    [loop]
    for (uint si = 0u; si < kSteps; ++si)
    {
        const float t = tStart + (float(si) + jitter) * stepLen;
        const float3 pRel = rayDir * t;
        const float dens = vcSampleCloudDensity(pRel, camPos, (t < 3000.0f));
        if (dens > 1e-5f)
        {
            // 4-tap sun light-march with multi-scattering approximation + powder effect
            float sunTau = 0.0f;
            float lStep = 28.0f;
            [unroll]
            for (int li = 0; li < 4; ++li)
            {
                const float3 lRel = pRel + sunDir * (lStep * (float(li) + 0.5f));
                sunTau += vcSampleCloudDensity(lRel, camPos, false) * lStep;
                lStep *= 1.65f;
            }
            const float beer = max(exp(-sunTau * 1.15f), 0.28f * exp(-sunTau * 0.28f));
            const float powder = 1.0f - 0.62f * exp(-dens * stepLen * 2.2f);
            const float shellAlt = vcShellAltitudeAboveCam(pRel);
            const float h01 = saturate((shellAlt - hBot) / max(hTop - hBot, 1.0f));
            const float3 ambCol = lerp(ambBot, ambTop, smoothstep(0.05f, 0.85f, h01));
            const float3 lightningCol = float3(0.75f, 0.85f, 1.0f) * (lightningAng * (0.4f + 0.6f * (1.0f - h01)) * max(uSunColorAndSkyScale.w, 0.35f));

            float3 stepRadiance =
                (sunLight * (beer * powder * (0.55f + 2.65f * phase)) + ambCol * (0.65f + 0.35f * beer) + lightningCol) * cloudTint;

            // From below, a closed deck shines with the light that it lets through: about as bright as white things on
            // the ground, darker where it is thick.
            const float thick = 1.0f - exp(-sunTau * 0.42f);
            const float3 deckRadiance = uDeck.rgb * ((0.50f + 0.75f * saturate(rayDir.z)) * lerp(1.0f + deckContrast, 1.0f - deckContrast, thick));
            stepRadiance = lerp(stepRadiance, deckRadiance + lightningCol * cloudTint, uDeck.w);

            // The haze in front of a closed deck has the colour of the deck near the horizon. For open clouds: see below.
            stepRadiance = lerp(stepRadiance, horizonHazeCol, vcHaze(t) * uDeck.w);

            const float stepExt = dens * stepLen;
            const float stepTrans = exp(-stepExt);
            const float distFade = lerp(1.0f - smoothstep(6000.0f, kMaxCloudDist, t), vcSeenFrom(t) * horizonElevFade, uDeck.w);
            const float effTrans = lerp(1.0f, stepTrans, distFade);
            const float contrib = transmittance * (1.0f - effTrans);
            accumLight += stepRadiance * contrib;
            weightedDist += t * contrib;
            weightSum += contrib;
            transmittance *= effTrans;
            if (transmittance < 0.015f)
            {
                transmittance = 0.0f;
                break;
            }
        }
    }

    // Far away open clouds melt into the haze, which has the colour of the sky behind them. That has to be done to the sum:
    // when it was taken from every step, forty thin steps far away still added up to a dark band that ended sharply just
    // above the horizon. A closed deck hides the sky all the way down.
    const float meanDist = (weightSum > 1e-4f) ? (weightedDist / weightSum) : tStart;
    const float left = lerp(vcSeenFrom(meanDist) * horizonElevFade * (1.0f - vcHaze(meanDist)), 1.0f, uDeck.w);
    accumLight *= left;
    transmittance = lerp(1.0f, transmittance, left);

    float4 curCloud = float4(min(accumLight, float3(24.0f, 24.0f, 24.0f)), saturate(transmittance));

    // 4-frame temporal reprojection using average cloud hit distance (smooth convergence, zero ghosting)
    if ((uFrameAndFlags.y & 2u) != 0u)
    {
        const float reprojDist = (weightSum > 1e-4f) ? (weightedDist / weightSum) : clamp(0.5f * (tStart + tEnd), 180.0f, 4800.0f);
        const float3 pCamRel = rayDir * reprojDist;
        const float4 prevClip = mul(uPrevViewProjForCurrCamRel, float4(pCamRel, 1.0f));
        if (prevClip.w > 1e-4f)
        {
            const float invPw = rcp(prevClip.w);
            const float2 prevUv = float2(0.5f + 0.5f * prevClip.x * invPw, 0.5f - 0.5f * prevClip.y * invPw);
            if (!any(isnan(prevUv)) && !any(isinf(prevUv)) &&
                prevUv.x >= 0.002f && prevUv.x <= 0.998f &&
                prevUv.y >= 0.002f && prevUv.y <= 0.998f)
            {
                const float4 prevCloud = gPrevCloudsHist.SampleLevel(sLinearClamp, prevUv, 0.0f);
                if (all(isfinite(prevCloud)))
                {
                    const float uvMotion = length(prevUv - uv);
                    const float alphaDiff = abs(curCloud.a - prevCloud.a);
                    const float blendAlpha = clamp(0.24f + uvMotion * 16.0f + alphaDiff * 0.45f + flashInt * 0.55f, 0.22f, 0.85f);
                    curCloud = lerp(prevCloud, curCloud, blendAlpha);
                }
            }
        }
    }

    gCurrCloudsOut[dtid.xy] = curCloud;
}

[numthreads(8, 8, 1)]
void CSWeatherVolCloudsComposite(uint3 dtid : SV_DispatchThreadID)
{
    const uint fullW = max(uDims.x, 1u);
    const uint fullH = max(uDims.y, 1u);
    if (dtid.x >= fullW || dtid.y >= fullH)
    {
        return;
    }
    const float blendW = saturate(uCloudColorAndBlend.w);
    if (blendW <= 1e-3f)
    {
        return;
    }

    const int2 px = int2(dtid.xy);
    const float rawD = gSceneDepthComp.Load(int3(px, 0));
    const bool isSky = vcIsSkyDepth(rawD);
    const float2 uv = (float2(px) + 0.5f) / float2(float(fullW), float(fullH));

    float depthVis = 1.0f;
    if (!isSky)
    {
        // Strictly mask volumetric sky clouds behind all scene geometry (masts, palms, islands, buildings)
        // when the camera is below the cloud deck. Only blend in front of distant skyboxes when flying inside/above clouds.
        const float slabBottom = uWindDriftAndSlab.z;
        if (uCamOriginAndTime.z < slabBottom - 25.0f)
        {
            return;
        }
        const float3 p = vcReconstructCamRel(uv, rawD);
        const float dist = length(p);
        const float worldZ = p.z + uCamOriginAndTime.z;
        if (dist < 420.0f || worldZ < slabBottom - 10.0f)
        {
            return;
        }
        depthVis = smoothstep(420.0f, 750.0f, dist);
    }
    if (depthVis <= 1e-3f)
    {
        return;
    }

    const float4 cloud = gVolCloudsSrv.SampleLevel(sLinearClamp, uv, 0.0f);
    if (any(isnan(cloud)) || any(isinf(cloud)))
    {
        return;
    }
    const float cloudOpacity = saturate(1.0f - cloud.a);
    if (cloudOpacity <= 1e-4f && dot(cloud.rgb, cloud.rgb) <= 1e-7f)
    {
        return;
    }

    const float4 hdr = gWorldHdrUav[px];
    if (any(isnan(hdr.rgb)) || any(isinf(hdr.rgb)))
    {
        return;
    }

    const bool hasReactive = ((uFrameAndFlags.y & 4u) != 0u);
    const bool hasAlphaOptDepth = ((uFrameAndFlags.y & 8u) != 0u);
    const bool hasPreAlphaHdr = ((uFrameAndFlags.y & 16u) != 0u);

    float3 preAlphaSky = float3(0.0f, 0.0f, 0.0f);
    bool preAlphaValid = false;
    if (hasPreAlphaHdr)
    {
        const float3 rawPre = gPreAlphaHdrComp.Load(int3(px, 0)).rgb;
        if (all(isfinite(rawPre)))
        {
            preAlphaSky = max(rawPre, 0.0f);
            preAlphaValid = true;
        }
    }

    // Physical foreground-alpha transmittance: alpha-blended tree foliage / glass does not write
    // opaque depth (so isSky == true). Using exact log-domain optical depth + pre-alpha sky color
    // composites volumetric clouds strictly BEHIND foreground alpha geometry without bleaching leaves.
    float alphaTrans = 1.0f;
    if (hasAlphaOptDepth)
    {
        const uint tauQ = gAlphaOptDepthComp.Load(int3(px, 0));
        if (tauQ > 0u)
        {
            alphaTrans = exp(-float(tauQ) * (1.0f / 4096.0f));
        }
        else if (hasReactive)
        {
            alphaTrans = 1.0f - saturate(gReactiveMaskComp.Load(int3(px, 0)));
        }
    }
    else
    {
        if (hasReactive)
        {
            alphaTrans = 1.0f - saturate(gReactiveMaskComp.Load(int3(px, 0)));
        }
        if (preAlphaValid)
        {
            // Darkening coverage over pre-alpha sky (unaffected by additive VolRays sunbeams):
            // catches LDR alpha-blended foliage cleanly even when DXR optical depth is inactive.
            const float3 darkCover = max(preAlphaSky - max(hdr.rgb, 0.0f), 0.0f);
            const float maxDark = max(darkCover.r, max(darkCover.g, darkCover.b));
            const float skyRef = max(0.06f, max(preAlphaSky.r, max(preAlphaSky.g, preAlphaSky.b)));
            const float darkAlphaCov = smoothstep(0.025f, 0.14f, maxDark / skyRef);
            alphaTrans = min(alphaTrans, 1.0f - darkAlphaCov);
        }
    }

    if (alphaTrans <= 1e-3f)
    {
        return;
    }

    const float effBlend = saturate(blendW * depthVis);
    if (effBlend <= 1e-3f)
    {
        return;
    }
    const float effTrans = lerp(1.0f, saturate(cloud.a), effBlend);
    float3 outRgb;
    if (preAlphaValid)
    {
        // Exact compositing behind foreground alpha:
        // hdr = C_fg + T_alpha * C_sky  =>  C_fg + T_alpha * (C_sky * effTrans + cloud * effBlend)
        //                                 = hdr + T_alpha * (C_sky * (effTrans - 1) + cloud * effBlend)
        outRgb = max(
            max(hdr.rgb, 0.0f) + alphaTrans * (preAlphaSky * (effTrans - 1.0f) + max(cloud.rgb, 0.0f) * effBlend),
            0.0f);
    }
    else
    {
        const float scaledBlend = effBlend * alphaTrans;
        const float scaledTrans = lerp(1.0f, saturate(cloud.a), scaledBlend);
        outRgb = max(hdr.rgb, 0.0f) * scaledTrans + max(cloud.rgb, 0.0f) * scaledBlend;
    }
    gWorldHdrUav[px] = float4(outRgb, hdr.a);
}
)");
        return kVolCloudsHlsl.c_str();
    }

    namespace
    {
        constexpr U32 kCloudMapDim = 256u;
        constexpr float kCloudMapSpanM = 2048.0f;
        constexpr U32 kCloudShapeNoiseDim = 64u;
        constexpr U32 kCloudDetailNoiseDim = 32u;

        struct CloudMapRootConstsCpu
        {
            std::array<float, 4> originAndSpan;
            std::array<float, 4> covAndWind;
            std::array<float, 4> frontGeo;
            std::array<float, 4> frontTiming;
        };
        static_assert(sizeof(CloudMapRootConstsCpu) == 64u);

        struct VolCloudsCbCpu
        {
            std::array<float, 16> invViewProj;
            std::array<float, 16> prevViewProjForCurrCamRel;
            std::array<float, 4> camOriginAndTime;
            std::array<float, 4> sunDirAndVis;
            std::array<float, 4> sunColorAndSkyScale;
            std::array<float, 4> skyHorizonAndCloudCov;
            std::array<float, 4> skyZenithAndCloudDark;
            std::array<float, 4> cloudColorAndBlend;
            std::array<float, 4> cloudMapOriginAndInvSpan;
            std::array<float, 4> windDriftAndSlab;
            std::array<float, 4> lightningParams;
            std::array<float, 4> prevCamDeltaAndPad;
            std::array<U32, 4> dims;
            std::array<U32, 4> frameAndFlags;
            std::array<float, 4> deck;
        };
        static_assert(sizeof(VolCloudsCbCpu) == 336u);
        constexpr std::size_t kVolCloudsCbSlotStride = 512u;

        struct VolCloudsUploadState
        {
            ID3D12Resource* cbUpload = nullptr;
            void* cbMapped = nullptr;
            ID3D12Device* ownerDevice = nullptr;
        };

        VolCloudsUploadState& volCloudsUploadState() noexcept
        {
            static VolCloudsUploadState s;
            return s;
        }

        void ensureVolCloudsCbUploadLocked(ID3D12Device* dev) noexcept
        {
            auto& u = volCloudsUploadState();
            if (u.cbUpload && u.ownerDevice == dev)
            {
                return;
            }
            if (u.cbUpload)
            {
                if (u.cbMapped)
                {
                    u.cbUpload->Unmap(0u, nullptr);
                    u.cbMapped = nullptr;
                }
                u.cbUpload->Release();
                u.cbUpload = nullptr;
            }
            u.ownerDevice = dev;
            if (!dev) return;

            D3D12_HEAP_PROPERTIES upHeap = {};
            upHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
            upHeap.CreationNodeMask = 1u;
            upHeap.VisibleNodeMask = 1u;

            D3D12_RESOURCE_DESC bufDesc = {};
            bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            bufDesc.Width = static_cast<UINT64>(kVolCloudsCbSlotStride * 3u);
            bufDesc.Height = 1u;
            bufDesc.DepthOrArraySize = 1u;
            bufDesc.MipLevels = 1u;
            bufDesc.Format = DXGI_FORMAT_UNKNOWN;
            bufDesc.SampleDesc.Count = 1u;
            bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

            if (SUCCEEDED(dev->CreateCommittedResource(
                    &upHeap, D3D12_HEAP_FLAG_NONE, &bufDesc,
                    D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                    IID_PPV_ARGS(&u.cbUpload))) && u.cbUpload)
            {
                (void)u.cbUpload->SetName(L"Firedodo_WeatherVolCloudsCB");
                D3D12_RANGE rr{0u, 0u};
                if (FAILED(u.cbUpload->Map(0u, &rr, &u.cbMapped)))
                {
                    u.cbMapped = nullptr;
                }
            }
        }

        inline float wcSrgbToLinear(float c) noexcept
        {
            const float s = std::isfinite(c) ? std::clamp(c, 0.0f, 1.0f) : 0.0f;
            return (s <= 0.04045f) ? (s / 12.92f) : std::pow((s + 0.055f) / 1.055f, 2.4f);
        }

        void syncCloudMapUnifiedSrvLocked(
            FiredodoD3D12NativeCutoverState& st,
            DirectNativeNextGenState& ng,
            U32 currentFrameSlot) noexcept
        {
            if (!st.directPresentDevice || !st.directPresentSrvMasterHeap || !st.directPresentSrvHeap ||
                st.directPresentSrvDescriptorSize == 0u || !ng.weatherCloudMapD3D12)
            {
                return;
            }
            if (ng.lastBoundWeatherCloudMap == ng.weatherCloudMapD3D12 &&
                ng.lastBoundWeatherCloudMapHeap == st.directPresentSrvMasterHeap)
            {
                return;
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
            srvDesc.Format = DXGI_FORMAT_R16_FLOAT;
            srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srvDesc.Texture2D.MipLevels = 1u;

            D3D12_CPU_DESCRIPTOR_HANDLE masterCpu =
                st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
            masterCpu.ptr += static_cast<SIZE_T>(kDirectNativeWeatherCloudMapSrvSlot) *
                             st.directPresentSrvDescriptorSize;
            st.directPresentDevice->CreateShaderResourceView(ng.weatherCloudMapD3D12, &srvDesc, masterCpu);
            firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWeatherCloudMapSrvSlot);

            const D3D12_CPU_DESCRIPTOR_HANDLE curSlotCpu = unifiedSvCpuHandle(
                st.directPresentSrvHeap, st.directPresentSrvDescriptorSize,
                currentFrameSlot % kDirectNativeSrvFrameRegionCount, 0u, kDirectNativeWeatherCloudMapSrvSlot);
            st.directPresentDevice->CopyDescriptorsSimple(
                1u, curSlotCpu, masterCpu, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

            ng.lastBoundWeatherCloudMap = ng.weatherCloudMapD3D12;
            ng.lastBoundWeatherCloudMapHeap = st.directPresentSrvMasterHeap;
        }

        void syncVolCloudsUnifiedSrvLocked(
            FiredodoD3D12NativeCutoverState& st,
            DirectNativeNextGenState& ng,
            ID3D12Resource* activeCloudTex) noexcept
        {
            if (!st.directPresentDevice || !st.directPresentSrvMasterHeap ||
                st.directPresentSrvDescriptorSize == 0u || !activeCloudTex)
            {
                return;
            }
            if (ng.lastBoundWeatherVolClouds == activeCloudTex &&
                ng.lastBoundWeatherVolCloudsHeap == st.directPresentSrvMasterHeap)
            {
                return;
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
            srvDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srvDesc.Texture2D.MipLevels = 1u;

            // Update only CPU master heap + dirty bit so in-flight shader-visible regions are never mutated;
            // the next frame's syncMasterSrvHeapToFrameSlotLocked safely mirrors slot 8254u into its retired region.
            D3D12_CPU_DESCRIPTOR_HANDLE masterCpu =
                st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
            masterCpu.ptr += static_cast<SIZE_T>(kDirectNativeWeatherVolCloudsSrvSlot) *
                             st.directPresentSrvDescriptorSize;
            st.directPresentDevice->CreateShaderResourceView(activeCloudTex, &srvDesc, masterCpu);
            firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWeatherVolCloudsSrvSlot);

            ng.lastBoundWeatherVolClouds = activeCloudTex;
            ng.lastBoundWeatherVolCloudsHeap = st.directPresentSrvMasterHeap;
        }
    } // namespace

    bool ensureDirectNativeWeatherCloudMapResourcesLocked(
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        if (!dev || ng.weatherCloudMapInitFailed)
        {
            return false;
        }
        if (ng.weatherCloudMapD3D12 && ng.weatherCloudMapRootSig && ng.weatherCloudMapPso)
        {
            return true;
        }

        if (!ng.weatherCloudMapD3D12)
        {
            D3D12_HEAP_PROPERTIES defHeap = {};
            defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
            defHeap.CreationNodeMask = 1u;
            defHeap.VisibleNodeMask = 1u;

            D3D12_RESOURCE_DESC texDesc = {};
            texDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            texDesc.Width = kCloudMapDim;
            texDesc.Height = kCloudMapDim;
            texDesc.DepthOrArraySize = 1u;
            texDesc.MipLevels = 1u;
            texDesc.Format = DXGI_FORMAT_R16_FLOAT;
            texDesc.SampleDesc.Count = 1u;
            texDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

            if (FAILED(dev->CreateCommittedResource(
                    &defHeap, D3D12_HEAP_FLAG_NONE, &texDesc,
                    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                    nullptr, IID_PPV_ARGS(&ng.weatherCloudMapD3D12))) ||
                !ng.weatherCloudMapD3D12)
            {
                ng.weatherCloudMapInitFailed = true;
                return false;
            }
            (void)ng.weatherCloudMapD3D12->SetName(L"Firedodo_WeatherCloudMap2D_256");
        }

        if (!ng.weatherCloudMapRootSig)
        {
            D3D12_DESCRIPTOR_RANGE uavRange = {};
            uavRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
            uavRange.NumDescriptors = 1u;
            uavRange.BaseShaderRegister = 0u;

            D3D12_ROOT_PARAMETER params[2] = {};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            params[0].Constants.ShaderRegister = 0u;
            params[0].Constants.Num32BitValues = 16u;
            params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[1].DescriptorTable.NumDescriptorRanges = 1u;
            params[1].DescriptorTable.pDescriptorRanges = &uavRange;
            params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
            rsDesc.NumParameters = 2u;
            rsDesc.pParameters = params;

            ID3DBlob* sigBlob = nullptr;
            ID3DBlob* errBlob = nullptr;
            const HRESULT serHr = D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
            if (errBlob) errBlob->Release();
            if (FAILED(serHr) || !sigBlob)
            {
                if (sigBlob) sigBlob->Release();
                ng.weatherCloudMapInitFailed = true;
                return false;
            }
            const HRESULT rsHr = dev->CreateRootSignature(
                0u, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(),
                IID_PPV_ARGS(&ng.weatherCloudMapRootSig));
            sigBlob->Release();
            if (FAILED(rsHr) || !ng.weatherCloudMapRootSig)
            {
                ng.weatherCloudMapInitFailed = true;
                return false;
            }
        }

        return ensurePassPipelines(ng.weatherCloudMapInitFailed, [&]() noexcept {
            return compileAndCreateSm50ComputePsoLocked(
                dev, ng.weatherCloudMapRootSig, "weather_cloudmap2d_cs_v4", firedodoGetNativeWeatherCloudMapHlsl(),
                "CSWeatherCloudMap2D", ng.weatherCloudMapPso);
        });
    }

    bool recordDirectNativeWeatherCloudMapPassLocked(
        const DirectNativeWeatherCloudMapContext& ctx) noexcept
    {
        if (!ctx.cmdList || !ctx.st.directPresentSrvHeap || !ctx.weatherSnap.hasCloudMap())
        {
            return false;
        }
        if (!ensureDirectNativeWeatherCloudMapResourcesLocked(ctx.st, ctx.ng))
        {
            return false;
        }
        syncCloudMapUnifiedSrvLocked(ctx.st, ctx.ng, ctx.frameSlot);

        // Snap world origin to 8.0m texel steps (2048m / 256) for zero cloud-shadow swim
        constexpr float kTexelWorldM = kCloudMapSpanM / static_cast<float>(kCloudMapDim);
        const float snapX = std::floor(ctx.camOrigin[0] / kTexelWorldM) * kTexelWorldM;
        const float snapY = std::floor(ctx.camOrigin[1] / kTexelWorldM) * kTexelWorldM;
        ctx.ng.weatherCloudMapOriginXY = {snapX, snapY};

        const bool clearWeatherOnly =
            ctx.weatherSnap.active &&
            (ctx.weatherSnap.targetPreset == firedodo_weather::WeatherPresetId::Clear) &&
            !ctx.weatherSnap.coastalFrontActive;
        const float effCov = ctx.weatherSnap.active
            ? (clearWeatherOnly
                ? std::clamp(ctx.weatherSnap.cloudCoverage * ctx.weatherSnap.cloudBlendWeight, 0.0f, 1.0f)
                : std::clamp(std::max(ctx.weatherSnap.cloudCoverage * ctx.weatherSnap.cloudBlendWeight, ctx.eepCloudCoverage), 0.0f, 1.0f))
            : std::clamp(ctx.eepCloudCoverage, 0.0f, 1.0f);
        const auto regCloudOff = computeRegionModOffsetXY(ctx.regionHandle, 2048u);
        auto wrapCloud2048 = [](float v) noexcept -> float {
            float w = std::fmod(v, 2048.0f);
            if (w < 0.0f) w += 2048.0f;
            return w;
        };
        const float driftX = wrapCloud2048(ctx.weatherSnap.cloudDriftXY[0] - regCloudOff[0]);
        const float driftY = wrapCloud2048(ctx.weatherSnap.cloudDriftXY[1] - regCloudOff[1]);

        CloudMapRootConstsCpu rc{};
        rc.originAndSpan = {snapX, snapY, kCloudMapSpanM, ctx.weatherSnap.cloudTimeSec};
        rc.covAndWind = {effCov, ctx.weatherSnap.cloudDarkness, driftX, driftY};
        rc.frontGeo = {
            ctx.weatherSnap.coastalFrontOriginXY[0],
            ctx.weatherSnap.coastalFrontOriginXY[1],
            ctx.weatherSnap.coastalFrontDirXY[0],
            ctx.weatherSnap.coastalFrontDirXY[1]};
        rc.frontTiming = {
            ctx.weatherSnap.coastalFrontPosAlongDir,
            std::clamp(ctx.weatherSnap.coastalFrontHalfWidth, 8.0f, 512.0f),
            ctx.weatherSnap.coastalFrontActive ? 1.0f : 0.0f,
            1.37f};

        const U32 slot = ctx.frameSlot % kDirectNativeSrvFrameRegionCount;
        const D3D12_CPU_DESCRIPTOR_HANDLE uavCpu = unifiedSvCpuHandle(
            ctx.st.directPresentSrvHeap, ctx.st.directPresentSrvDescriptorSize,
            slot, kUnifiedPostPassesBase + kUnifiedWeatherCloudMapOffset, 0u);
        const D3D12_GPU_DESCRIPTOR_HANDLE uavGpu = unifiedSvGpuHandle(
            ctx.st.directPresentSrvHeap, ctx.st.directPresentSrvDescriptorSize,
            slot, kUnifiedPostPassesBase + kUnifiedWeatherCloudMapOffset, 0u);

        D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc = {};
        uavDesc.Format = DXGI_FORMAT_R16_FLOAT;
        uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
        ctx.st.directPresentDevice->CreateUnorderedAccessView(ctx.ng.weatherCloudMapD3D12, nullptr, &uavDesc, uavCpu);

        D3D12_RESOURCE_BARRIER toUav = {};
        toUav.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        toUav.Transition.pResource = ctx.ng.weatherCloudMapD3D12;
        toUav.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        toUav.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        toUav.Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        ctx.cmdList->ResourceBarrier(1u, &toUav);

        ctx.cmdList->SetComputeRootSignature(ctx.ng.weatherCloudMapRootSig);
        ctx.cmdList->SetPipelineState(ctx.ng.weatherCloudMapPso);
        ctx.cmdList->SetComputeRoot32BitConstants(0u, 16u, &rc, 0u);
        ctx.cmdList->SetComputeRootDescriptorTable(1u, uavGpu);
        ctx.cmdList->Dispatch(kCloudMapDim / 8u, kCloudMapDim / 8u, 1u);

        D3D12_RESOURCE_BARRIER toSrv = toUav;
        toSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        toSrv.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        ctx.cmdList->ResourceBarrier(1u, &toSrv);

        ctx.perf.resourceBarrierCalls += 2u;
        ctx.perf.resourceTransitionsCount += 2u;
        ctx.ng.weatherCloudMapValid = true;
        return true;
    }

    bool ensureDirectNativeWeatherVolCloudsResourcesLocked(
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng,
        U32 renderW,
        U32 renderH) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        if (!dev || ng.weatherVolCloudsInitFailed || renderW < 4u || renderH < 4u)
        {
            return false;
        }
        ensureVolCloudsCbUploadLocked(dev);

        const U32 qW = std::max<U32>(1u, (renderW + 1u) / 2u);
        const U32 qH = std::max<U32>(1u, (renderH + 1u) / 2u);

        D3D12_HEAP_PROPERTIES defHeap = {};
        defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
        defHeap.CreationNodeMask = 1u;
        defHeap.VisibleNodeMask = 1u;

        // 1. Static 128^3 Perlin-Worley Shape Noise (~8 MiB RGBA8) + 32^3 Detail Erosion Noise (128 KiB)
        if (!ng.weatherCloudShapeNoise3D)
        {
            D3D12_RESOURCE_DESC d3 = {};
            d3.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE3D;
            d3.Width = kCloudShapeNoiseDim;
            d3.Height = kCloudShapeNoiseDim;
            d3.DepthOrArraySize = static_cast<UINT16>(kCloudShapeNoiseDim);
            d3.MipLevels = 1u;
            d3.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            d3.SampleDesc.Count = 1u;
            d3.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            if (FAILED(dev->CreateCommittedResource(
                    &defHeap, D3D12_HEAP_FLAG_NONE, &d3,
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr,
                    IID_PPV_ARGS(&ng.weatherCloudShapeNoise3D))) ||
                !ng.weatherCloudShapeNoise3D)
            {
                ng.weatherVolCloudsInitFailed = true;
                return false;
            }
            (void)ng.weatherCloudShapeNoise3D->SetName(L"Firedodo_WeatherCloudShapeNoise128");
            ng.weatherCloudNoiseBaked = false;
        }
        if (!ng.weatherCloudDetailNoise3D)
        {
            D3D12_RESOURCE_DESC d3 = {};
            d3.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE3D;
            d3.Width = kCloudDetailNoiseDim;
            d3.Height = kCloudDetailNoiseDim;
            d3.DepthOrArraySize = static_cast<UINT16>(kCloudDetailNoiseDim);
            d3.MipLevels = 1u;
            d3.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            d3.SampleDesc.Count = 1u;
            d3.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            if (FAILED(dev->CreateCommittedResource(
                    &defHeap, D3D12_HEAP_FLAG_NONE, &d3,
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr,
                    IID_PPV_ARGS(&ng.weatherCloudDetailNoise3D))) ||
                !ng.weatherCloudDetailNoise3D)
            {
                ng.weatherVolCloudsInitFailed = true;
                return false;
            }
            (void)ng.weatherCloudDetailNoise3D->SetName(L"Firedodo_WeatherCloudDetailNoise32");
            ng.weatherCloudNoiseBaked = false;
        }

        // 2. Quarter-res ping-pong temporal history textures (R16G16B16A16_FLOAT)
        if (ng.weatherVolCloudsWidth != qW || ng.weatherVolCloudsHeight != qH ||
            !ng.weatherVolCloudsHistoryD3D12[0] || !ng.weatherVolCloudsHistoryD3D12[1])
        {
            for (U32 i = 0u; i < 2u; ++i)
            {
                if (ng.weatherVolCloudsHistoryD3D12[i])
                {
                    // The pictures that are still on their way may read them.
                    const U64 oldBytes = static_cast<U64>(ng.weatherVolCloudsWidth) * ng.weatherVolCloudsHeight * 8u;
                    try
                    {
                        st.deferredReleaseQueue.push_back(
                            {ng.weatherVolCloudsHistoryD3D12[i], st.directPresentFenceValue + 1u, oldBytes});
                    }
                    catch (...) { ng.weatherVolCloudsHistoryD3D12[i]->Release(); }
                    ng.weatherVolCloudsHistoryD3D12[i] = nullptr;
                }
            }
            D3D12_RESOURCE_DESC histDesc = {};
            histDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            histDesc.Width = qW;
            histDesc.Height = qH;
            histDesc.DepthOrArraySize = 1u;
            histDesc.MipLevels = 1u;
            histDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            histDesc.SampleDesc.Count = 1u;
            histDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            for (U32 i = 0u; i < 2u; ++i)
            {
                if (FAILED(firedodo_d3d12_kept_surfaces::createWorldSurface(
                        dev, &defHeap, D3D12_HEAP_FLAG_NONE, &histDesc,
                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                        nullptr, &ng.weatherVolCloudsHistoryD3D12[i])) ||
                    !ng.weatherVolCloudsHistoryD3D12[i])
                {
                    ng.weatherVolCloudsInitFailed = true;
                    return false;
                }
                (void)ng.weatherVolCloudsHistoryD3D12[i]->SetName(
                    i == 0u ? L"Firedodo_WeatherVolCloudsHist0" : L"Firedodo_WeatherVolCloudsHist1");
            }
            ng.weatherVolCloudsWidth = qW;
            ng.weatherVolCloudsHeight = qH;
            ng.weatherVolCloudsPingPongIdx = 0u;
            ng.weatherVolCloudsHistoryValid = false;
            ng.lastBoundWeatherVolClouds = nullptr;
        }

        // 3. Noise bake root sig
        if (!ng.weatherCloudBakeRootSig)
        {
            D3D12_DESCRIPTOR_RANGE uavRange = {};
            uavRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
            uavRange.NumDescriptors = 2u;
            uavRange.BaseShaderRegister = 0u;

            D3D12_ROOT_PARAMETER params[2] = {};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            params[0].Constants.ShaderRegister = 0u;
            params[0].Constants.Num32BitValues = 4u;
            params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[1].DescriptorTable.NumDescriptorRanges = 1u;
            params[1].DescriptorTable.pDescriptorRanges = &uavRange;
            params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
            rsDesc.NumParameters = 2u;
            rsDesc.pParameters = params;

            ID3DBlob* sigBlob = nullptr;
            ID3DBlob* errBlob = nullptr;
            const HRESULT serHr = D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
            if (errBlob) errBlob->Release();
            if (FAILED(serHr) || !sigBlob)
            {
                if (sigBlob) sigBlob->Release();
                ng.weatherVolCloudsInitFailed = true;
                return false;
            }
            const HRESULT rsHr = dev->CreateRootSignature(
                0u, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(),
                IID_PPV_ARGS(&ng.weatherCloudBakeRootSig));
            sigBlob->Release();
            if (FAILED(rsHr) || !ng.weatherCloudBakeRootSig)
            {
                ng.weatherVolCloudsInitFailed = true;
                return false;
            }
        }

        // 4. Separate tight Root Signatures for Raymarch (t0..t4, u0) and Composite (t5..t7, u1)
        //    so no root descriptor table is ever left unbound or state-crossed across barriers.
        D3D12_STATIC_SAMPLER_DESC vcSamps[2] = {};
        vcSamps[0].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        vcSamps[0].AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        vcSamps[0].AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        vcSamps[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        vcSamps[0].ShaderRegister = 0u;
        vcSamps[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

        vcSamps[1].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        vcSamps[1].AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        vcSamps[1].AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        vcSamps[1].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        vcSamps[1].ShaderRegister = 1u;
        vcSamps[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

        if (!ng.weatherVolCloudsRootSig)
        {
            D3D12_DESCRIPTOR_RANGE rayRanges[2] = {};
            rayRanges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            rayRanges[0].NumDescriptors = 5u;
            rayRanges[0].BaseShaderRegister = 0u;
            rayRanges[0].OffsetInDescriptorsFromTableStart = 0u;
            rayRanges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
            rayRanges[1].NumDescriptors = 1u;
            rayRanges[1].BaseShaderRegister = 0u;
            rayRanges[1].OffsetInDescriptorsFromTableStart = 5u;

            D3D12_ROOT_PARAMETER params[2] = {};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
            params[0].Descriptor.ShaderRegister = 0u;
            params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[1].DescriptorTable.NumDescriptorRanges = 2u;
            params[1].DescriptorTable.pDescriptorRanges = rayRanges;
            params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
            rsDesc.NumParameters = 2u;
            rsDesc.pParameters = params;
            rsDesc.NumStaticSamplers = 2u;
            rsDesc.pStaticSamplers = vcSamps;

            ID3DBlob* sigBlob = nullptr;
            ID3DBlob* errBlob = nullptr;
            const HRESULT serHr = D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
            if (errBlob) errBlob->Release();
            if (FAILED(serHr) || !sigBlob)
            {
                if (sigBlob) sigBlob->Release();
                ng.weatherVolCloudsInitFailed = true;
                return false;
            }
            const HRESULT rsHr = dev->CreateRootSignature(
                0u, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(),
                IID_PPV_ARGS(&ng.weatherVolCloudsRootSig));
            sigBlob->Release();
            if (FAILED(rsHr) || !ng.weatherVolCloudsRootSig)
            {
                ng.weatherVolCloudsInitFailed = true;
                return false;
            }
            (void)ng.weatherVolCloudsRootSig->SetName(L"Firedodo_WeatherVolCloudsRayRootSig");
        }

        if (!ng.weatherVolCloudsCompRootSig)
        {
            D3D12_DESCRIPTOR_RANGE compRanges[2] = {};
            compRanges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            compRanges[0].NumDescriptors = 5u; // t5=currHist, t6=depth, t7=reactiveMask, t8=alphaOptDepth, t9=preAlphaHdr
            compRanges[0].BaseShaderRegister = 5u;
            compRanges[0].RegisterSpace = 0u;
            compRanges[0].OffsetInDescriptorsFromTableStart = 0u;
            compRanges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
            compRanges[1].NumDescriptors = 1u;
            compRanges[1].BaseShaderRegister = 1u;
            compRanges[1].RegisterSpace = 0u;
            compRanges[1].OffsetInDescriptorsFromTableStart = 5u;

            D3D12_ROOT_PARAMETER params[2] = {};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
            params[0].Descriptor.ShaderRegister = 0u;
            params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[1].DescriptorTable.NumDescriptorRanges = 2u;
            params[1].DescriptorTable.pDescriptorRanges = compRanges;
            params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
            rsDesc.NumParameters = 2u;
            rsDesc.pParameters = params;
            rsDesc.NumStaticSamplers = 2u;
            rsDesc.pStaticSamplers = vcSamps;

            ID3DBlob* sigBlob = nullptr;
            ID3DBlob* errBlob = nullptr;
            const HRESULT serHr = D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
            if (errBlob) errBlob->Release();
            if (FAILED(serHr) || !sigBlob)
            {
                if (sigBlob) sigBlob->Release();
                ng.weatherVolCloudsInitFailed = true;
                return false;
            }
            const HRESULT rsHr = dev->CreateRootSignature(
                0u, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(),
                IID_PPV_ARGS(&ng.weatherVolCloudsCompRootSig));
            sigBlob->Release();
            if (FAILED(rsHr) || !ng.weatherVolCloudsCompRootSig)
            {
                ng.weatherVolCloudsInitFailed = true;
                return false;
            }
            (void)ng.weatherVolCloudsCompRootSig->SetName(L"Firedodo_WeatherVolCloudsCompRootSig");
        }

        if (ng.weatherCloudBakePso && ng.weatherVolCloudsRaymarchPso && ng.weatherVolCloudsCompositePso)
        {
            return true;
        }
        return ensurePassPipelines(ng.weatherVolCloudsInitFailed, [&]() noexcept {
            const char* hlsl = firedodoGetNativeWeatherVolCloudsHlsl();
            const bool bake = compileAndCreateSm50ComputePsoLocked(
                dev, ng.weatherCloudBakeRootSig, "weather_cloudnoise_bake_cs_v3", firedodoGetNativeWeatherCloudNoiseBakeHlsl(),
                "CSWeatherBakeCloudNoise3D", ng.weatherCloudBakePso);
            const bool raymarch = compileAndCreateSm50ComputePsoLocked(
                dev, ng.weatherVolCloudsRootSig, "weather_volclouds_raymarch_cs_v5", hlsl,
                "CSWeatherVolCloudsRaymarch", ng.weatherVolCloudsRaymarchPso);
            const bool composite = compileAndCreateSm50ComputePsoLocked(
                dev, ng.weatherVolCloudsCompRootSig, "weather_volclouds_composite_cs_v4", hlsl,
                "CSWeatherVolCloudsComposite", ng.weatherVolCloudsCompositePso);
            return bake && raymarch && composite;
        });
    }

    bool recordDirectNativeWeatherVolCloudsPassLocked(
        const DirectNativeWeatherVolCloudsContext& ctx) noexcept
    {
        if (!ctx.cmdList || !ctx.st.directPresentSrvHeap || !ctx.sceneDepthRes || !ctx.worldHdrRes ||
            !ctx.weatherSnap.hasVolumetricClouds())
        {
            return false;
        }
        const bool clearWeatherOnly =
            ctx.weatherSnap.active &&
            (ctx.weatherSnap.targetPreset == firedodo_weather::WeatherPresetId::Clear) &&
            !ctx.weatherSnap.coastalFrontActive;
        const float effCov = ctx.weatherSnap.active
            ? (clearWeatherOnly
                ? std::clamp(ctx.weatherSnap.cloudCoverage * ctx.weatherSnap.cloudBlendWeight, 0.0f, 1.0f)
                : std::clamp(std::max(ctx.weatherSnap.cloudCoverage * ctx.weatherSnap.cloudBlendWeight, ctx.eepCloudCoverage), 0.0f, 1.0f))
            : std::clamp(ctx.eepCloudCoverage, 0.0f, 1.0f);
        if (effCov <= 0.025f && !ctx.weatherSnap.coastalFrontActive)
        {
            return false;
        }
        if (!ensureDirectNativeWeatherVolCloudsResourcesLocked(ctx.st, ctx.ng, ctx.renderW, ctx.renderH))
        {
            return false;
        }
        auto& u = volCloudsUploadState();
        if (!u.cbUpload || !u.cbMapped)
        {
            return false;
        }

        const U32 slot = ctx.frameSlot % kDirectNativeSrvFrameRegionCount;

        // One-time GPU bake of the static 128^3 Perlin-Worley + 32^3 Detail 3D noise textures
        if (!ctx.ng.weatherCloudNoiseBaked)
        {
            D3D12_UNORDERED_ACCESS_VIEW_DESC uav3d = {};
            uav3d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            uav3d.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE3D;
            uav3d.Texture3D.MipSlice = 0u;
            uav3d.Texture3D.FirstWSlice = 0u;

            uav3d.Texture3D.WSize = kCloudShapeNoiseDim;
            ctx.st.directPresentDevice->CreateUnorderedAccessView(
                ctx.ng.weatherCloudShapeNoise3D, nullptr, &uav3d,
                unifiedSvCpuHandle(ctx.st.directPresentSrvHeap, ctx.st.directPresentSrvDescriptorSize,
                    slot, kUnifiedPostPassesBase + kUnifiedWeatherCloudBakeOffset, 0u));

            uav3d.Texture3D.WSize = kCloudDetailNoiseDim;
            ctx.st.directPresentDevice->CreateUnorderedAccessView(
                ctx.ng.weatherCloudDetailNoise3D, nullptr, &uav3d,
                unifiedSvCpuHandle(ctx.st.directPresentSrvHeap, ctx.st.directPresentSrvDescriptorSize,
                    slot, kUnifiedPostPassesBase + kUnifiedWeatherCloudBakeOffset, 1u));

            const D3D12_GPU_DESCRIPTOR_HANDLE bakeGpu = unifiedSvGpuHandle(
                ctx.st.directPresentSrvHeap, ctx.st.directPresentSrvDescriptorSize,
                slot, kUnifiedPostPassesBase + kUnifiedWeatherCloudBakeOffset, 0u);

            ctx.cmdList->SetComputeRootSignature(ctx.ng.weatherCloudBakeRootSig);
            ctx.cmdList->SetPipelineState(ctx.ng.weatherCloudBakePso);
            ctx.cmdList->SetComputeRootDescriptorTable(1u, bakeGpu);

            const U32 shapeConsts[4] = {kCloudShapeNoiseDim, 0u, 0u, 0u};
            ctx.cmdList->SetComputeRoot32BitConstants(0u, 4u, shapeConsts, 0u);
            ctx.cmdList->Dispatch(kCloudShapeNoiseDim / 4u, kCloudShapeNoiseDim / 4u, kCloudShapeNoiseDim / 4u);

            const U32 detailConsts[4] = {kCloudDetailNoiseDim, 1u, 0u, 0u};
            ctx.cmdList->SetComputeRoot32BitConstants(0u, 4u, detailConsts, 0u);
            ctx.cmdList->Dispatch(kCloudDetailNoiseDim / 4u, kCloudDetailNoiseDim / 4u, kCloudDetailNoiseDim / 4u);

            D3D12_RESOURCE_BARRIER bakeDone[2] = {};
            bakeDone[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            bakeDone[0].Transition.pResource = ctx.ng.weatherCloudShapeNoise3D;
            bakeDone[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            bakeDone[0].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            bakeDone[0].Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            bakeDone[1] = bakeDone[0];
            bakeDone[1].Transition.pResource = ctx.ng.weatherCloudDetailNoise3D;
            ctx.cmdList->ResourceBarrier(2u, bakeDone);
            ctx.perf.resourceBarrierCalls += 1u;
            ctx.perf.resourceTransitionsCount += 2u;
            ctx.ng.weatherCloudNoiseBaked = true;
        }

        if (ctx.worldTeleported ||
            ctx.ng.lastWeatherCloudsHistoryResetSerial != ctx.weatherSnap.historyResetSerial)
        {
            ctx.ng.weatherVolCloudsHistoryValid = false;
            ctx.ng.lastWeatherCloudsHistoryResetSerial = ctx.weatherSnap.historyResetSerial;
        }

        const U32 prevIdx = ctx.ng.weatherVolCloudsPingPongIdx & 1u;
        const U32 currIdx = 1u - prevIdx;
        ID3D12Resource* const prevHistTex = ctx.ng.weatherVolCloudsHistoryD3D12[prevIdx];
        ID3D12Resource* const currHistTex = ctx.ng.weatherVolCloudsHistoryD3D12[currIdx];

        const float skyHdrScale = std::max(std::fabs(ctx.eepSunColorAndScale[3]), 0.12f);
        const float sunVis = std::clamp(ctx.sunDir[2] * 3.0f + 0.35f, 0.08f, 1.0f);
        const float cloudBlend = ctx.weatherSnap.active
            ? std::clamp(
                ctx.weatherSnap.cloudBlendWeight * 0.95f + (ctx.weatherSnap.coastalFrontActive ? 0.85f : 0.0f),
                clearWeatherOnly ? 0.0f : 0.25f,
                1.0f)
            : std::clamp(ctx.weatherSnap.enhancedEepStrength * 0.85f, 0.0f, 1.0f);

        // Keep cloud slab gracefully above camera if user flies to a skybox, otherwise 210m..530m world Z
        const float slabBottomZ = std::max(210.0f, ctx.camOrigin[2] + 115.0f);
        const float slabTopZ = slabBottomZ + 320.0f;

        VolCloudsCbCpu cb{};
        cb.invViewProj = ctx.invViewProj;
        cb.prevViewProjForCurrCamRel = ctx.prevViewProjForCurrCamRel;
        cb.camOriginAndTime = {ctx.camOrigin[0], ctx.camOrigin[1], ctx.camOrigin[2], ctx.weatherSnap.cloudTimeSec};
        cb.sunDirAndVis = {ctx.sunDir[0], ctx.sunDir[1], ctx.sunDir[2], sunVis};
        cb.sunColorAndSkyScale = {
            wcSrgbToLinear(ctx.eepSunColorAndScale[0]) * skyHdrScale * 2.2f,
            wcSrgbToLinear(ctx.eepSunColorAndScale[1]) * skyHdrScale * 2.2f,
            wcSrgbToLinear(ctx.eepSunColorAndScale[2]) * skyHdrScale * 2.2f,
            skyHdrScale};
        cb.skyHorizonAndCloudCov = {
            wcSrgbToLinear(ctx.eepSkyHorizon[0]) * skyHdrScale,
            wcSrgbToLinear(ctx.eepSkyHorizon[1]) * skyHdrScale,
            wcSrgbToLinear(ctx.eepSkyHorizon[2]) * skyHdrScale,
            effCov};
        cb.skyZenithAndCloudDark = {
            wcSrgbToLinear(ctx.eepSkyZenith[0]) * skyHdrScale,
            wcSrgbToLinear(ctx.eepSkyZenith[1]) * skyHdrScale,
            wcSrgbToLinear(ctx.eepSkyZenith[2]) * skyHdrScale,
            std::clamp(ctx.weatherSnap.cloudDarkness, 0.0f, 1.0f)};
        cb.cloudColorAndBlend = {
            std::clamp(wcSrgbToLinear(ctx.eepCloudColor[0]) * 1.45f + 0.18f, 0.15f, 1.35f),
            std::clamp(wcSrgbToLinear(ctx.eepCloudColor[1]) * 1.45f + 0.18f, 0.15f, 1.35f),
            std::clamp(wcSrgbToLinear(ctx.eepCloudColor[2]) * 1.45f + 0.18f, 0.15f, 1.35f),
            cloudBlend};
        cb.cloudMapOriginAndInvSpan = {
            ctx.ng.weatherCloudMapOriginXY[0],
            ctx.ng.weatherCloudMapOriginXY[1],
            1.0f / kCloudMapSpanM,
            (ctx.ng.weatherCloudMapValid && ctx.ng.weatherCloudMapD3D12) ? 1.0f : 0.0f};
        const auto regVolCloudOff = computeRegionModOffsetXY(ctx.regionHandle, 2048u);
        auto wrapVolCloud2048 = [](float v) noexcept -> float {
            float w = std::fmod(v, 2048.0f);
            if (w < 0.0f) w += 2048.0f;
            return w;
        };
        cb.windDriftAndSlab = {
            wrapVolCloud2048(ctx.weatherSnap.cloudDriftXY[0] - regVolCloudOff[0]),
            wrapVolCloud2048(ctx.weatherSnap.cloudDriftXY[1] - regVolCloudOff[1]),
            slabBottomZ,
            slabTopZ};
        cb.lightningParams = {
            ctx.weatherSnap.lightningFlashIntensity,
            ctx.weatherSnap.lightningDirXY[0],
            ctx.weatherSnap.lightningDirXY[1],
            std::max(ctx.farZ, 128.0f)};
        cb.prevCamDeltaAndPad = {ctx.prevCamDelta[0], ctx.prevCamDelta[1], ctx.prevCamDelta[2], 0.0f};
        cb.dims = {ctx.renderW, ctx.renderH, ctx.ng.weatherVolCloudsWidth, ctx.ng.weatherVolCloudsHeight};
        const U32 flags =
            (ctx.reverseZ ? 1u : 0u) |
            ((ctx.ng.weatherVolCloudsHistoryValid && ctx.hasValidPrevHistory && !ctx.worldTeleported) ? 2u : 0u) |
            ((ctx.reactiveMaskRes != nullptr) ? 4u : 0u) |
            ((ctx.alphaOptDepthRes != nullptr) ? 8u : 0u) |
            ((ctx.preAlphaHdrRes != nullptr) ? 16u : 0u);
        cb.frameAndFlags = {ctx.frameIndex, flags, 0u, 0u};
        cb.deck = {
            ctx.weatherDaylight.onWhite[0],
            ctx.weatherDaylight.onWhite[1],
            ctx.weatherDaylight.onWhite[2],
            ctx.weatherDaylight.closed};

        std::memcpy(
            static_cast<std::uint8_t*>(u.cbMapped) + static_cast<std::size_t>(slot) * kVolCloudsCbSlotStride,
            &cb,
            sizeof(VolCloudsCbCpu));
        const D3D12_GPU_VIRTUAL_ADDRESS cbVa =
            u.cbUpload->GetGPUVirtualAddress() + static_cast<UINT64>(slot) * kVolCloudsCbSlotStride;

        auto vcCpu = [&](U32 localIdx) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
            return unifiedSvCpuHandle(
                ctx.st.directPresentSrvHeap, ctx.st.directPresentSrvDescriptorSize,
                slot, kUnifiedPostPassesBase + kUnifiedWeatherVolCloudsOffset, localIdx);
        };
        const D3D12_GPU_DESCRIPTOR_HANDLE rayTableGpu = unifiedSvGpuHandle(
            ctx.st.directPresentSrvHeap, ctx.st.directPresentSrvDescriptorSize,
            slot, kUnifiedPostPassesBase + kUnifiedWeatherVolCloudsOffset, 0u);
        const D3D12_GPU_DESCRIPTOR_HANDLE compTableGpu = unifiedSvGpuHandle(
            ctx.st.directPresentSrvHeap, ctx.st.directPresentSrvDescriptorSize,
            slot, kUnifiedPostPassesBase + kUnifiedWeatherVolCloudsOffset, 6u);

        D3D12_SHADER_RESOURCE_VIEW_DESC srv2dR16 = {};
        srv2dR16.Format = DXGI_FORMAT_R16_FLOAT;
        srv2dR16.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv2dR16.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv2dR16.Texture2D.MipLevels = 1u;

        D3D12_SHADER_RESOURCE_VIEW_DESC srv3dRgba8 = {};
        srv3dRgba8.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        srv3dRgba8.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
        srv3dRgba8.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv3dRgba8.Texture3D.MipLevels = 1u;

        D3D12_SHADER_RESOURCE_VIEW_DESC srvDepth = srv2dR16;
        srvDepth.Format = DXGI_FORMAT_R32_FLOAT;

        D3D12_SHADER_RESOURCE_VIEW_DESC srvRgba16 = srv2dR16;
        srvRgba16.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;

        D3D12_SHADER_RESOURCE_VIEW_DESC srvReact = srv2dR16;
        srvReact.Format = DXGI_FORMAT_R8_UNORM;

        D3D12_SHADER_RESOURCE_VIEW_DESC srvOptDepth = srv2dR16;
        srvOptDepth.Format = DXGI_FORMAT_R32_UINT;

        D3D12_UNORDERED_ACCESS_VIEW_DESC uavRgba16 = {};
        uavRgba16.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        uavRgba16.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;

        // Raymarch table [0..5]: t0=cloudMap2D, t1=shape3D, t2=detail3D, t3=depth, t4=prevHist, u0=currHist
        ID3D12Resource* const cloudMapSrvRes =
            (ctx.ng.weatherCloudMapValid && ctx.ng.weatherCloudMapD3D12)
                ? ctx.ng.weatherCloudMapD3D12
                : nullptr;
        ctx.st.directPresentDevice->CreateShaderResourceView(cloudMapSrvRes, &srv2dR16, vcCpu(0u));
        ctx.st.directPresentDevice->CreateShaderResourceView(ctx.ng.weatherCloudShapeNoise3D, &srv3dRgba8, vcCpu(1u));
        ctx.st.directPresentDevice->CreateShaderResourceView(ctx.ng.weatherCloudDetailNoise3D, &srv3dRgba8, vcCpu(2u));
        ctx.st.directPresentDevice->CreateShaderResourceView(ctx.sceneDepthRes, &srvDepth, vcCpu(3u));
        ctx.st.directPresentDevice->CreateShaderResourceView(prevHistTex, &srvRgba16, vcCpu(4u));
        ctx.st.directPresentDevice->CreateUnorderedAccessView(currHistTex, nullptr, &uavRgba16, vcCpu(5u));

        // Composite table [6..11]: t5=currHist, t6=depth, t7=reactiveMask, t8=alphaOptDepth, t9=preAlphaHdr, u1=worldHdr
        ctx.st.directPresentDevice->CreateShaderResourceView(currHistTex, &srvRgba16, vcCpu(6u));
        ctx.st.directPresentDevice->CreateShaderResourceView(ctx.sceneDepthRes, &srvDepth, vcCpu(7u));
        ctx.st.directPresentDevice->CreateShaderResourceView(ctx.reactiveMaskRes, &srvReact, vcCpu(8u));
        ctx.st.directPresentDevice->CreateShaderResourceView(ctx.alphaOptDepthRes, &srvOptDepth, vcCpu(9u));
        ctx.st.directPresentDevice->CreateShaderResourceView(ctx.preAlphaHdrRes, &srvRgba16, vcCpu(10u));
        ctx.st.directPresentDevice->CreateUnorderedAccessView(ctx.worldHdrRes, nullptr, &uavRgba16, vcCpu(11u));

        // On Async Compute queue, stageABars/stageBBars bracket hist[0..1] in NON_PIXEL_SHADER_RESOURCE;
        // on Direct queue, hist[0..1] rest in PS|NON_PS so pixel shaders can sample slot 8254u safely.
        const D3D12_RESOURCE_STATES histRestState = ctx.runningOnComputeQueue
            ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE
            : (D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

        // Transition currHist -> UAV
        D3D12_RESOURCE_BARRIER toCurrUav = {};
        toCurrUav.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        toCurrUav.Transition.pResource = currHistTex;
        toCurrUav.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        toCurrUav.Transition.StateBefore = histRestState;
        toCurrUav.Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        ctx.cmdList->ResourceBarrier(1u, &toCurrUav);

        ctx.cmdList->SetComputeRootSignature(ctx.ng.weatherVolCloudsRootSig);
        ctx.cmdList->SetComputeRootConstantBufferView(0u, cbVa);
        ctx.cmdList->SetComputeRootDescriptorTable(1u, rayTableGpu);
        ctx.cmdList->SetPipelineState(ctx.ng.weatherVolCloudsRaymarchPso);
        ctx.cmdList->Dispatch((ctx.ng.weatherVolCloudsWidth + 7u) / 8u, (ctx.ng.weatherVolCloudsHeight + 7u) / 8u, 1u);

        // Transition currHist -> SRV and (if needed) worldHdr -> UAV
        D3D12_RESOURCE_BARRIER midBarriers[2] = {};
        U32 midCount = 0u;
        midBarriers[midCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        midBarriers[midCount].Transition.pResource = currHistTex;
        midBarriers[midCount].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        midBarriers[midCount].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        midBarriers[midCount].Transition.StateAfter = histRestState;
        ++midCount;
        if (!ctx.worldHdrAlreadyUav)
        {
            midBarriers[midCount].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            midBarriers[midCount].Transition.pResource = ctx.worldHdrRes;
            midBarriers[midCount].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            midBarriers[midCount].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
            midBarriers[midCount].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            ++midCount;
        }
        ctx.cmdList->ResourceBarrier(midCount, midBarriers);

        ctx.cmdList->SetComputeRootSignature(ctx.ng.weatherVolCloudsCompRootSig);
        ctx.cmdList->SetComputeRootConstantBufferView(0u, cbVa);
        ctx.cmdList->SetComputeRootDescriptorTable(1u, compTableGpu);
        ctx.cmdList->SetPipelineState(ctx.ng.weatherVolCloudsCompositePso);
        ctx.cmdList->Dispatch((ctx.renderW + 7u) / 8u, (ctx.renderH + 7u) / 8u, 1u);

        if (!ctx.worldHdrAlreadyUav)
        {
            D3D12_RESOURCE_BARRIER backRt = {};
            backRt.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            backRt.Transition.pResource = ctx.worldHdrRes;
            backRt.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            backRt.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            backRt.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
            ctx.cmdList->ResourceBarrier(1u, &backRt);
            ctx.perf.resourceBarrierCalls += 1u;
            ctx.perf.resourceTransitionsCount += 1u;
        }

        ctx.perf.resourceBarrierCalls += 2u;
        ctx.perf.resourceTransitionsCount += (1u + midCount);
        ctx.ng.weatherVolCloudsPingPongIdx = currIdx;
        ctx.ng.weatherVolCloudsHistoryValid = true;
        syncVolCloudsUnifiedSrvLocked(ctx.st, ctx.ng, currHistTex);
        return true;
    }

    bool syncDirectNativeWaterTerrainHeightLocked(
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng,
        D3D12FramePerfStats& perf,
        ID3D12GraphicsCommandList* cmdList,
        const std::array<SeaLandMap, 2>& land,
        std::array<std::array<float, 3>, 2>& outPlaces) noexcept
    {
        constexpr std::size_t kMaps = kSeaLandSpanM.size();
        constexpr std::size_t kMapBytes = static_cast<std::size_t>(kSeaLandTexels * kSeaLandTexels) * sizeof(float);
        static_assert(kSeaLandTexels * sizeof(float) % D3D12_TEXTURE_DATA_PITCH_ALIGNMENT == 0u);
        static_assert(kMapBytes % D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT == 0u);
        ID3D12Device* dev = st.directPresentDevice;
        if (!dev || !cmdList)
        {
            return false;
        }
        outPlaces = {};
        if (!land[0].heights && !land[1].heights)
        {
            return false;
        }

        if (!ng.waterTerrainHeightD3D12)
        {
            D3D12_HEAP_PROPERTIES defHeap = {};
            defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
            defHeap.CreationNodeMask = 1u;
            defHeap.VisibleNodeMask = 1u;

            D3D12_RESOURCE_DESC texDesc = {};
            texDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            texDesc.Width = kSeaLandTexels;
            texDesc.Height = kSeaLandTexels;
            texDesc.DepthOrArraySize = static_cast<UINT16>(kMaps);
            texDesc.MipLevels = 1u;
            texDesc.Format = DXGI_FORMAT_R32_FLOAT;
            texDesc.SampleDesc.Count = 1u;
            if (FAILED(dev->CreateCommittedResource(
                    &defHeap, D3D12_HEAP_FLAG_NONE, &texDesc,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                    nullptr, IID_PPV_ARGS(&ng.waterTerrainHeightD3D12))) ||
                !ng.waterTerrainHeightD3D12)
            {
                return false;
            }
            (void)ng.waterTerrainHeightD3D12->SetName(L"Firedodo_WaterTerrainHeight256");
            ng.waterTerrainHeightUploadedGen = {0u, 0u};
        }

        if (!ng.waterTerrainHeightUpload)
        {
            D3D12_HEAP_PROPERTIES upHeap = {};
            upHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
            upHeap.CreationNodeMask = 1u;
            upHeap.VisibleNodeMask = 1u;

            // Each map has its own half, and is made anew less often than every third picture.
            D3D12_RESOURCE_DESC bufDesc = {};
            bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            bufDesc.Width = static_cast<UINT64>(kMaps * kMapBytes);
            bufDesc.Height = 1u;
            bufDesc.DepthOrArraySize = 1u;
            bufDesc.MipLevels = 1u;
            bufDesc.Format = DXGI_FORMAT_UNKNOWN;
            bufDesc.SampleDesc.Count = 1u;
            bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            if (FAILED(dev->CreateCommittedResource(
                    &upHeap, D3D12_HEAP_FLAG_NONE, &bufDesc,
                    D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                    IID_PPV_ARGS(&ng.waterTerrainHeightUpload))) ||
                !ng.waterTerrainHeightUpload)
            {
                return false;
            }
            (void)ng.waterTerrainHeightUpload->SetName(L"Firedodo_WaterTerrainHeightUpload");
        }

        for (std::size_t m = 0u; m < kMaps; ++m)
        {
            const auto& heights = land[m].heights;
            void* mapped = nullptr;
            D3D12_RANGE rr{0u, 0u};
            if (!heights || heights->size() * sizeof(float) != kMapBytes ||
                land[m].version == ng.waterTerrainHeightUploadedGen[m] ||
                FAILED(ng.waterTerrainHeightUpload->Map(0u, &rr, &mapped)) || !mapped)
            {
                continue;
            }
            std::memcpy(static_cast<std::uint8_t*>(mapped) + m * kMapBytes, heights->data(), kMapBytes);
            ng.waterTerrainHeightUpload->Unmap(0u, nullptr);

            D3D12_RESOURCE_BARRIER toCopy = {};
            toCopy.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            toCopy.Transition.pResource = ng.waterTerrainHeightD3D12;
            toCopy.Transition.Subresource = static_cast<UINT>(m);
            toCopy.Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            toCopy.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
            cmdList->ResourceBarrier(1u, &toCopy);

            D3D12_TEXTURE_COPY_LOCATION dst = {};
            dst.pResource = ng.waterTerrainHeightD3D12;
            dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            dst.SubresourceIndex = static_cast<UINT>(m);

            D3D12_TEXTURE_COPY_LOCATION src = {};
            src.pResource = ng.waterTerrainHeightUpload;
            src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            src.PlacedFootprint.Offset = static_cast<UINT64>(m * kMapBytes);
            src.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R32_FLOAT;
            src.PlacedFootprint.Footprint.Width = kSeaLandTexels;
            src.PlacedFootprint.Footprint.Height = kSeaLandTexels;
            src.PlacedFootprint.Footprint.Depth = 1u;
            src.PlacedFootprint.Footprint.RowPitch = kSeaLandTexels * sizeof(float);

            cmdList->CopyTextureRegion(&dst, 0u, 0u, 0u, &src, nullptr);

            D3D12_RESOURCE_BARRIER toSrv = toCopy;
            toSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
            toSrv.Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            cmdList->ResourceBarrier(1u, &toSrv);

            perf.resourceBarrierCalls += 2u;
            perf.resourceTransitionsCount += 2u;
            ng.waterTerrainHeightUploadedGen[m] = land[m].version;
        }
        bool anyThere = false;
        for (std::size_t m = 0u; m < kMaps; ++m)
        {
            if (land[m].heights && land[m].version == ng.waterTerrainHeightUploadedGen[m])
            {
                outPlaces[m] = {land[m].corner[0], land[m].corner[1], 1.0f / kSeaLandSpanM[m]};
                anyThere = true;
            }
        }
        return anyThere;
    }

    void bindDirectNativeWaterLandLocked(
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng,
        U32 frameSlot,
        ID3D12Resource* land) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        if (!dev || !land || !st.directPresentSrvMasterHeap || !st.directPresentSrvHeap ||
            st.directPresentSrvDescriptorSize == 0u ||
            (ng.boundWaterLandD3D12 == land && ng.boundWaterLandHeap == st.directPresentSrvMasterHeap))
        {
            return;
        }
        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
        srvDesc.Format = DXGI_FORMAT_R32_FLOAT;
        srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
        srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srvDesc.Texture2DArray.MipLevels = 1u;
        srvDesc.Texture2DArray.ArraySize = land->GetDesc().DepthOrArraySize; // the shaders ask for it (firedodoOceanLandRises)

        D3D12_CPU_DESCRIPTOR_HANDLE masterCpu =
            st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
        masterCpu.ptr += static_cast<SIZE_T>(kDirectNativeWaterTerrainHeightSrvSlot) *
                         st.directPresentSrvDescriptorSize;
        dev->CreateShaderResourceView(land, &srvDesc, masterCpu);
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWaterTerrainHeightSrvSlot);

        const D3D12_CPU_DESCRIPTOR_HANDLE curSlotCpu = unifiedSvCpuHandle(
            st.directPresentSrvHeap, st.directPresentSrvDescriptorSize,
            frameSlot % kDirectNativeSrvFrameRegionCount, 0u, kDirectNativeWaterTerrainHeightSrvSlot);
        dev->CopyDescriptorsSimple(
            1u, curSlotCpu, masterCpu, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

        ng.boundWaterLandD3D12 = land;
        ng.boundWaterLandHeap = st.directPresentSrvMasterHeap;
    }

    void releaseDirectNativeWeatherCloudsAuxResourcesLocked() noexcept
    {
        auto& u = volCloudsUploadState();
        if (u.cbUpload)
        {
            if (u.cbMapped)
            {
                u.cbUpload->Unmap(0u, nullptr);
                u.cbMapped = nullptr;
            }
            u.cbUpload->Release();
            u.cbUpload = nullptr;
        }
        u.ownerDevice = nullptr;
    }
} // namespace firedodo_d3d12_cutover
