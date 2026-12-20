// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_weather_precip.cpp
 * @brief Native D3D12 512x512 top-down shelter heightmap and procedural GPU rain/snow pass.
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_weather_precip.h"
#include "firedodo_weather_audio.h"
#include "firedodo_d3d12_pipelines_internal.h"
#include "firedodo_d3d12_pso_library_internal.h"
#include "lldir.h"
#include "llimage.h"
#include "llimagepng.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace firedodo_d3d12_cutover
{
    const char* firedodoGetNativeWeatherShelterHlsl() noexcept
    {
        static const char* const kNativeWeatherShelterHlsl = R"(
cbuffer WeatherShelterRootCB : register(b0)
{
    row_major float4x4 uMvp;
};

struct VSShelterIn
{
    float3 position : POSITION;
};

float4 VSShelterDepth(VSShelterIn input) : SV_Position
{
    return mul(uMvp, float4(input.position, 1.0f));
}
)";
        return kNativeWeatherShelterHlsl;
    }

    const char* firedodoGetNativeWeatherShelterAudioProbeHlsl() noexcept
    {
        static const char* const kNativeWeatherShelterAudioProbeHlsl = R"(
cbuffer ShelterAudioProbeCB : register(b0)
{
    int4   uCamTexAndDim; // xy=camTexXY, z=shelterDim(512), w=0
    float4 uHeightParams; // x=camZ, y=topZ, z=rangeZ(128), w=0
};

Texture2D<float>    gShelterDepth : register(t0);
RWByteAddressBuffer gAudioStats   : register(u0);

[numthreads(1, 1, 1)]
void CSWeatherShelterAudioProbe(uint3 dtid : SV_DispatchThreadID)
{
    const int maxC = max(uCamTexAndDim.z - 1, 0);
    const int cx = clamp(uCamTexAndDim.x, 0, maxC);
    const int cy = clamp(uCamTexAndDim.y, 0, maxC);
    const float camZ = uHeightParams.x;
    const float topZ = uHeightParams.y;
    const float rangeZ = uHeightParams.z;

    uint centerHits = 0u;
    float minClearance = 32.0f;
    [loop]
    for (int dy = -1; dy <= 1; ++dy)
    {
        [loop]
        for (int dx = -1; dx <= 1; ++dx)
        {
            const int2 p = clamp(int2(cx + dx, cy + dy), int2(0, 0), int2(maxC, maxC));
            const float d = gShelterDepth.Load(int3(p, 0));
            if (d > 0.0001f && d < 0.9995f)
            {
                const float roofZ = topZ - d * rangeZ;
                if (roofZ > camZ + 0.35f)
                {
                    ++centerHits;
                    minClearance = min(minClearance, roofZ - camZ);
                }
            }
        }
    }

    uint encHits = 0u;
    [loop]
    for (int gy = -4; gy <= 4; ++gy)
    {
        [loop]
        for (int gx = -4; gx <= 4; ++gx)
        {
            const int2 p = clamp(int2(cx + gx * 8, cy + gy * 8), int2(0, 0), int2(maxC, maxC));
            const float d = gShelterDepth.Load(int3(p, 0));
            if (d > 0.0001f && d < 0.9995f)
            {
                const float roofZ = topZ - d * rangeZ;
                if (roofZ > camZ + 0.35f)
                {
                    ++encHits;
                }
            }
        }
    }

    const float uRoof = float(centerHits) * (1.0f / 9.0f);
    const float enc = float(encHits) * (1.0f / 81.0f);
    const float rDist = clamp(minClearance, 0.5f, 32.0f);
    gAudioStats.Store4(0u, uint4(asuint(uRoof), asuint(enc), asuint(rDist), 1u));
}
)";
        return kNativeWeatherShelterAudioProbeHlsl;
    }

    const char* firedodoGetNativeWeatherPrecipHlsl() noexcept
    {
        static const char* const kNativeWeatherPrecipHlsl = R"(
cbuffer WeatherPrecipRootCB : register(b0)
{
    row_major float4x4 uViewProj;
    float4 uCamOriginAndTime;    // xyz=camWorldPos, w=weatherTimeSec
    float4 uWindAndFall;         // xy=windXY(m/s), z=baseRainFallSpeed(m/s), w=rainIntensity(0..1)
    float4 uRainTintAndSize;     // rgb=linear HDR tint, w=dropSizeScale
    float4 uCamVelAndShutter;    // xyz=camVelocity(m/s), w=shutterTime(s)
    float4 uBoxSizeAndNearFade;  // xyz=boxSize(m), w=nearFadeM
    float4 uSnowParams;          // x=snowIntensity(0..1), y=snowSwirl(0..1), z=snowFallSpeed(m/s), w=rainInstanceCount
    float4 uShelterParams;       // x=shelterSnapX, y=shelterSnapY, z=shelterTopWorldZ, w=shelterRangeZ
    float4 uFrontOriginAndDir;   // xy=frontOriginXY, zw=frontDirXY
    float4 uFrontStateAndFlags;  // x=frontPosAlongDir, y=frontHalfWidth, z=flags(bit0=shelter,bit1=front), w=totalCount
    float4 uViewportInvAndRevZ;  // xy=1/targetDims, z=reverseZ(0/1), w=0
    float4 uPrecipDrift;         // xy=integratedWindDriftXY(m), z=integratedRainFallZ(m), w=integratedSnowFallZ(m)
};

Texture2D<float> gShelterDepth : register(t0);
Texture2D<float> gSceneDepth   : register(t1);
Texture2D<float> gSnowAtlas    : register(t2);
SamplerState     sPointClamp   : register(s0);
SamplerState     sLinearClamp  : register(s1);

struct VSPrecipOut
{
    float4 positionCS : SV_Position;
    float2 uv         : TEXCOORD0;
    float  alpha      : TEXCOORD1;
    float  isSnow     : TEXCOORD2;
    float4 snowAtlas  : TEXCOORD3; // xy = 2x2 tile origin (0 or 0.5), z = near-camera bokeh mip bias, w = unused
};

uint wpHashU32(uint x)
{
    x ^= x >> 16u;
    x *= 0x7feb352du;
    x ^= x >> 15u;
    x *= 0x846ca68bu;
    x ^= x >> 16u;
    return x;
}

float4 wpHash4(uint id)
{
    const uint h0 = wpHashU32(id * 4u + 0u);
    const uint h1 = wpHashU32(id * 4u + 1u);
    const uint h2 = wpHashU32(id * 4u + 2u);
    const uint h3 = wpHashU32(id * 4u + 3u);
    return float4(
        float(h0 & 0x00FFFFFFu) * (1.0f / 16777216.0f),
        float(h1 & 0x00FFFFFFu) * (1.0f / 16777216.0f),
        float(h2 & 0x00FFFFFFu) * (1.0f / 16777216.0f),
        float(h3 & 0x00FFFFFFu) * (1.0f / 16777216.0f));
}

float wpFrontNoise2D(float2 p)
{
    const float2 i = floor(p);
    const float2 f = frac(p);
    const float2 u = f * f * (3.0f - 2.0f * f);
    float h00 = frac(sin(dot(i + float2(0.0f, 0.0f), float2(127.1f, 311.7f))) * 43758.5453f);
    float h10 = frac(sin(dot(i + float2(1.0f, 0.0f), float2(127.1f, 311.7f))) * 43758.5453f);
    float h01 = frac(sin(dot(i + float2(0.0f, 1.0f), float2(127.1f, 311.7f))) * 43758.5453f);
    float h11 = frac(sin(dot(i + float2(1.0f, 1.0f), float2(127.1f, 311.7f))) * 43758.5453f);
    return lerp(lerp(h00, h10, u.x), lerp(h01, h11, u.x), u.y);
}

float wpEvalCoastalFrontWeight(float2 worldXY)
{
    const uint flags = uint(uFrontStateAndFlags.z + 0.5f);
    if ((flags & 2u) == 0u)
    {
        return 1.0f;
    }
    const float2 d = worldXY - uFrontOriginAndDir.xy;
    const float proj = dot(d, uFrontOriginAndDir.zw);
    const float warp = (wpFrontNoise2D(worldXY * 0.008f) - 0.5f) * 60.0f +
                       (wpFrontNoise2D(worldXY * 0.022f + float2(13.7f, 7.1f)) - 0.5f) * 24.0f;
    const float distFromCenter = abs(proj - uFrontStateAndFlags.x + warp);
    const float halfW = max(uFrontStateAndFlags.y, 12.0f);
    const float edgeSoft = max(halfW * 0.85f, 28.0f);
    return 1.0f - smoothstep(max(halfW - edgeSoft, 0.0f), halfW + edgeSoft, distFromCenter);
}

VSPrecipOut VSWeatherPrecip(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
{
    VSPrecipOut o;
    const uint rainCount = uint(max(uSnowParams.w, 0.0f) + 0.5f);
    const bool snowParticle = (instanceId >= rainCount);
    const float4 rnd = wpHash4(instanceId + (snowParticle ? 131071u : 0u));

    const float3 boxSize = max(uBoxSizeAndNearFade.xyz, float3(4.0f, 4.0f, 4.0f));
    const float t = uCamOriginAndTime.w;
    const float speedJitter = lerp(0.80f, 1.22f, rnd.w);

    float3 dropVel;
    float3 swirlOffset = float3(0.0f, 0.0f, 0.0f);
    if (!snowParticle)
    {
        const float fallSpeed = max(uWindAndFall.z, 2.0f) * speedJitter;
        dropVel = float3(uWindAndFall.x, uWindAndFall.y, -fallSpeed);
    }
    else
    {
        const float snowFall = max(uSnowParams.z, 0.35f) * speedJitter;
        const float swirlStr = saturate(uSnowParams.y);
        // Gentle 3D curl-like sinusoidal drift for snow; aerodynamic drag factor (0.32) keeps snow
        // falling downward at a realistic diagonal slant instead of flying horizontally sideways.
        dropVel = float3(uWindAndFall.x * 0.32f, uWindAndFall.y * 0.32f, -snowFall);
        const float phase = t * lerp(0.75f, 1.55f, rnd.w) + rnd.x * 6.283185f;
        const float swirlAmp = lerp(0.16f, 0.55f, swirlStr);
        swirlOffset = float3(
            sin(phase + rnd.y * 6.283185f) * swirlAmp,
            cos(phase * 0.83f + rnd.z * 6.283185f) * swirlAmp,
            sin(phase * 0.57f) * (swirlAmp * 0.20f));
    }

    // Deterministic world-locked toroidal wrapping around the camera using monotonically integrated drift
    // (wind gusts & preset transitions tilt streaks via dropVel without whipping particles backwards).
    const float3 integratedAdv = !snowParticle
        ? float3(uPrecipDrift.x, uPrecipDrift.y, -uPrecipDrift.z * speedJitter)
        : float3(uPrecipDrift.x * 0.32f, uPrecipDrift.y * 0.32f, -uPrecipDrift.w * speedJitter);
    const float3 worldAdvected = rnd.xyz * boxSize + integratedAdv + swirlOffset;
    const float3 rel = frac((worldAdvected - uCamOriginAndTime.xyz) / boxSize + 0.5f) - 0.5f;
    const float3 posCamRel = rel * boxSize;
    const float3 dropWorldPos = posCamRel + uCamOriginAndTime.xyz;

    // 1. Coastal Squall Front spatial gating (world XY)
    const float frontW = wpEvalCoastalFrontWeight(dropWorldPos.xy);

    // 2. Top-Down Ortho Shelter Map occlusion (stops rain & snow cleanly under roofs/bridges)
    const uint flags = uint(uFrontStateAndFlags.z + 0.5f);
    bool sheltered = false;
    if ((flags & 1u) != 0u && uShelterParams.w > 1.0f)
    {
        const float2 shelterUv = float2(
            (dropWorldPos.x - uShelterParams.x) * (1.0f / 64.0f) + 0.5f,
            0.5f - (dropWorldPos.y - uShelterParams.y) * (1.0f / 64.0f));
        if (shelterUv.x > 0.005f && shelterUv.x < 0.995f && shelterUv.y > 0.005f && shelterUv.y < 0.995f)
        {
            const float shelterDepth = gShelterDepth.SampleLevel(sPointClamp, shelterUv, 0.0f);
            if (shelterDepth < 0.9995f)
            {
                const float roofWorldZ = uShelterParams.z - shelterDepth * uShelterParams.w;
                if (dropWorldPos.z < roofWorldZ - 0.15f)
                {
                    sheltered = true;
                }
            }
        }
    }

    const float3 edgeDist = 0.5f - abs(rel);
    const float boxFade = saturate(min(edgeDist.x, min(edgeDist.y, edgeDist.z)) * 7.0f);
    const float camDist = length(posCamRel);
    const float nearM = max(uBoxSizeAndNearFade.w, 0.25f);
    const float nearFade = smoothstep(nearM * 0.55f, nearM * 1.85f, camDist);
    const float farFade = 1.0f - smoothstep(boxSize.x * 0.34f, boxSize.x * 0.49f, camDist);
    const float rateAlpha = snowParticle ? saturate(uSnowParams.x) : saturate(uWindAndFall.w);
    const float fade = sheltered ? 0.0f : (boxFade * nearFade * farFade * frontW * lerp(0.55f, 1.0f, rnd.w) * rateAlpha);

    if (fade <= 1e-3f || camDist <= 0.10f)
    {
        o.positionCS = float4(2.0f, 2.0f, 2.0f, 1.0f);
        o.uv = float2(0.0f, 0.0f);
        o.alpha = 0.0f;
        o.isSnow = snowParticle ? 1.0f : 0.0f;
        o.snowAtlas = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return o;
    }

    const float3 viewDir = posCamRel / max(camDist, 1e-3f);
    float3 sideVec;
    float3 upVec;
    float halfWidth;
    float streakLen;
    float4 snowAtlasInfo = float4(0.0f, 0.0f, 0.0f, 0.0f);

    if (!snowParticle)
    {
        const float3 relVel = dropVel - uCamVelAndShutter.xyz * 0.30f;
        const float velLen = length(relVel);
        upVec = (velLen > 1e-3f) ? (relVel / velLen) : float3(0.0f, 0.0f, -1.0f);
        const float dropSize = clamp(uRainTintAndSize.w, 0.35f, 2.0f);
        streakLen = clamp(velLen * max(uCamVelAndShutter.w, 0.012f), 0.09f, 0.44f) * dropSize;
        halfWidth = (0.0055f + camDist * 0.00065f) * dropSize;
        sideVec = cross(viewDir, upVec);
        const float sideLenSq = dot(sideVec, sideVec);
        sideVec = (sideLenSq > 1e-5f)
            ? (sideVec * rsqrt(sideLenSq))
            : normalize(cross(float3(1.0f, 0.0f, 0.0f), upVec + float3(0.0f, 0.001f, 0.0f)));
    }
    else
    {
        // Camera-facing textured 2x2 snowflake quad with gentle per-flake tumble rotation & near-camera bokeh.
        const float velLen = length(dropVel);
        const float3 velDir = (velLen > 1e-3f) ? (dropVel / velLen) : float3(0.0f, 0.0f, -1.0f);
        float3 baseSide = cross(viewDir, velDir);
        const float sideLenSq = dot(baseSide, baseSide);
        baseSide = (sideLenSq > 1e-5f)
            ? (baseSide * rsqrt(sideLenSq))
            : normalize(cross(float3(0.0f, 0.0f, 1.0f), viewDir + float3(0.001f, 0.0f, 0.0f)));
        const float3 baseUp = normalize(cross(baseSide, viewDir));

        // Weighted 2x2 tile selection: ~22% dendritic crystal, ~24% stellar plate, ~28% clump A, ~26% clump B
        const uint tileHash = wpHashU32(instanceId ^ 0x9E3779B9u);
        const float tileU = float(tileHash & 0xFFFFu) * (1.0f / 65535.0f);
        const uint tileIdx = (tileU < 0.22f) ? 0u : ((tileU < 0.46f) ? 1u : ((tileU < 0.74f) ? 2u : 3u));
        const float2 tileOrigin = float2((tileIdx & 1u) != 0u ? 0.5f : 0.0f, (tileIdx >= 2u) ? 0.5f : 0.0f);
        const float nearBokehBias = (1.0f - smoothstep(0.65f, 2.30f, camDist)) * 2.1f;
        snowAtlasInfo = float4(tileOrigin.x, tileOrigin.y, nearBokehBias, 0.0f);

        // Slow individual tumble rotation in view plane (lightly wind-stretched in heavy blizzards)
        const float blizzardT = saturate((velLen - 1.65f) * 0.55f);
        const float spinSpeed = lerp(-1.25f, 1.25f, rnd.y);
        const float rotAng = rnd.x * 6.2831853f + t * spinSpeed;
        float sR = 0.0f, cR = 1.0f;
        sincos(rotAng, sR, cR);
        sideVec = baseSide * cR + baseUp * sR;
        upVec   = -baseSide * sR + baseUp * cR;

        const float flakeRadius = lerp(0.024f, 0.052f, rnd.w) * (1.0f + camDist * 0.032f);
        halfWidth = flakeRadius;
        const float blizzardStretch = 1.0f + blizzardT * 0.45f;
        streakLen = flakeRadius * 2.0f * blizzardStretch;
    }

    static const float2 kQuadCorners[6] = {
        float2(-1.0f, 0.0f),
        float2( 1.0f, 0.0f),
        float2(-1.0f, 1.0f),
        float2(-1.0f, 1.0f),
        float2( 1.0f, 0.0f),
        float2( 1.0f, 1.0f)
    };
    const float2 corner = kQuadCorners[vertexId % 6u];
    const float3 vPosCamRel = posCamRel +
                              sideVec * (corner.x * halfWidth) +
                              upVec * ((corner.y - 0.5f) * streakLen);

    o.positionCS = mul(uViewProj, float4(vPosCamRel, 1.0f));
    o.uv = float2(corner.x * 0.5f + 0.5f, corner.y);
    o.alpha = fade;
    o.isSnow = snowParticle ? 1.0f : 0.0f;
    o.snowAtlas = snowAtlasInfo;
    return o;
}

float4 PSWeatherPrecip(VSPrecipOut i) : SV_Target0
{
    if (i.alpha <= 1e-3f)
    {
        discard;
    }
    // Software scene depth occlusion against render-res world depth (works identically at full upscaled
    // output resolution after DLSS-RR / DLSS SR / Native TAA without temporal particle erasure!).
    const float2 depthUv = saturate(i.positionCS.xy * uViewportInvAndRevZ.xy);
    const float sceneD = gSceneDepth.SampleLevel(sPointClamp, depthUv, 0.0f);
    if (uViewportInvAndRevZ.z > 0.5f)
    {
        if (i.positionCS.z < sceneD)
        {
            discard;
        }
    }
    else
    {
        if (i.positionCS.z > sceneD)
        {
            discard;
        }
    }
    if (i.isSnow > 0.5f)
    {
        // Sample 256x256 mipmapped 2x2 snowflake atlas (R8_UNORM, MaxLOD=7 prevents cross-tile bleed!)
        // with near-camera optical bokeh softness via SampleBias.
        const float2 tileLocalUv = clamp(saturate(i.uv), 0.02f, 0.98f);
        const float2 atlasUv = i.snowAtlas.xy + tileLocalUv * 0.5f;
        const float flakeMask = saturate(gSnowAtlas.SampleBias(sLinearClamp, atlasUv, i.snowAtlas.z));
        const float outAlpha = saturate(flakeMask * i.alpha * 0.92f);
        if (outAlpha <= 0.008f)
        {
            discard;
        }
        // Bright cool-white linear snow lit by active EEP sky/sun tint
        const float3 snowRgb = max(uRainTintAndSize.rgb * 1.48f + float3(0.035f, 0.040f, 0.052f), 0.0f);
        return float4(snowRgb, outAlpha);
    }

    const float across = sin(saturate(i.uv.x) * 3.14159265f);
    const float along = pow(saturate(i.uv.y), 0.65f) * pow(saturate(1.0f - i.uv.y), 1.35f) * 3.2f;
    const float shape = pow(max(across, 0.0f), 1.45f) * saturate(along);
    const float outAlpha = saturate(shape * i.alpha * 0.50f);
    if (outAlpha <= 0.004f)
    {
        discard;
    }
    return float4(max(uRainTintAndSize.rgb, 0.0f), outAlpha);
}
)";
        return kNativeWeatherPrecipHlsl;
    }

    const char* firedodoGetNativeWeatherLightningHlsl() noexcept
    {
        static const char* const kNativeWeatherLightningHlsl = R"(
struct LightningSegment
{
    float4 p0AndWidth;    // xyz=worldStart, w=halfWidthM (or glow radiusM if kind>=2)
    float4 p1AndProgress; // xyz=worldEnd,   w=progressT [0..1] along strike
    float4 meta;          // x=brightnessScale, y=kind (0=trunk,1=branch,2=cloudGlow,3=groundGlow), z=segId, w=extra
};

cbuffer WeatherLightningCB : register(b0)
{
    row_major float4x4 uViewProj;
    float4 uCamOriginAndAge;     // xyz=camWorldPos, w=ageSec [0..0.72]
    float4 uViewportInvAndRevZ;  // xy=1/targetWH, z=reverseZ(0/1), w=boltSeedHash01
    float4 uBoltParams;          // x=distanceM, y=isCloudToGround(0/1), z=fogExtinction, w=segCount
};

Texture2D<float>                   gSceneDepth : register(t0);
StructuredBuffer<LightningSegment> gSegments   : register(t1);
SamplerState                       sPointClamp : register(s0);

struct VSLightningOut
{
    float4 positionCS : SV_Position;
    float2 uv         : TEXCOORD0;
    float4 style      : TEXCOORD1; // x=intensity, y=kind, z=distFogKeep, w=progressT
};

float evalBoltPhaseEnvelope(float age, float progressT, float kind, float seed01, out float outCoreBoost)
{
    outCoreBoost = 1.0f;
    if (age < 0.0f || age >= 0.72f)
    {
        return 0.0f;
    }
    // Cloud exit glow (kind == 2): ignites right at leader break and pulses with restrikes
    if (kind > 1.5f && kind < 2.5f)
    {
        const float leader = (age < 0.055f) ? (0.40f + 0.50f * saturate(age / 0.055f)) : 0.0f;
        const float r0 = (age >= 0.050f) ? exp(-max(age - 0.055f, 0.0f) * 11.0f) : 0.0f;
        const float r1 = (age >= 0.220f) ? (0.65f * exp(-(age - 0.220f) * 14.0f)) : 0.0f;
        const float r2 = (age >= 0.420f) ? (0.38f * exp(-(age - 0.420f) * 11.0f)) : 0.0f;
        return saturate(leader + r0 + r1 + r2);
    }
    // Ground / water impact burst (kind == 3): erupts right when stepped leader contacts ground!
    if (kind >= 2.5f)
    {
        if (age < 0.050f)
        {
            return 0.0f;
        }
        const float rise = saturate((age - 0.050f) / 0.012f);
        const float r0 = exp(-max(age - 0.055f, 0.0f) * 13.0f) * rise;
        const float r1 = (age >= 0.220f) ? (0.58f * exp(-(age - 0.220f) * 17.0f)) : 0.0f;
        return saturate(r0 + r1);
    }

    const bool isBranch = (kind > 0.5f);
    // Phase 1: Stepped Leader racing downward from cloud base (0.000..0.055s)
    if (age < 0.055f)
    {
        const float headT = saturate(age / 0.055f);
        if (progressT > headT)
        {
            return 0.0f;
        }
        const float tipSpark = exp(-max(headT - progressT, 0.0f) * 12.0f);
        outCoreBoost = 0.85f + tipSpark * 1.25f;
        return (isBranch ? 0.30f : 0.48f) + tipSpark * (isBranch ? 0.38f : 0.58f);
    }

    // Phase 2: Explosive Return Stroke (0.055..0.210s) + Phase 3: Ionized Restrike Flickers (0.210..0.720s)
    const float postAge = age - 0.055f;
    const float returnWave = exp(-postAge * (isBranch ? 18.0f : 12.5f));
    // Per-bolt randomized restrike timings along the hot ionized trunk
    const float rs1Time = 0.215f + seed01 * 0.045f;
    const float rs2Time = 0.405f + frac(seed01 * 3.71f) * 0.065f;
    const float rs1 = (age >= rs1Time)
        ? ((isBranch ? 0.24f : 0.80f) * exp(-(age - rs1Time) * (isBranch ? 24.0f : 16.5f)))
        : 0.0f;
    const float rs2 = (!isBranch && age >= rs2Time)
        ? (0.48f * exp(-(age - rs2Time) * 14.0f))
        : 0.0f;
    const float shimmer = 0.88f + 0.12f * sin(age * 165.0f + progressT * 19.0f + seed01 * 25.0f);
    const float fadeTail = saturate((0.72f - age) * 7.5f);
    outCoreBoost = 1.05f + returnWave * 0.95f;
    return saturate((returnWave + rs1 + rs2) * shimmer) * fadeTail;
}

VSLightningOut VSLightningBolt(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
{
    VSLightningOut o;
    o.positionCS = float4(0.0f, 0.0f, 0.0f, 0.0f);
    o.uv = float2(0.0f, 0.0f);
    o.style = float4(0.0f, 0.0f, 1.0f, 0.0f);

    const uint segCount = uint(uBoltParams.w + 0.5f);
    if (instanceId >= segCount)
    {
        return o;
    }

    const LightningSegment seg = gSegments[instanceId];
    const float age = uCamOriginAndAge.w;
    const float kind = seg.meta.y;
    const float progressT = seg.p1AndProgress.w;
    float coreBoost = 1.0f;
    const float env = evalBoltPhaseEnvelope(age, progressT, kind, uViewportInvAndRevZ.w, coreBoost);
    if (env <= 1e-4f)
    {
        return o;
    }

    const float3 camOrigin = uCamOriginAndAge.xyz;
    static const float2 kQuad[6] = {
        float2(-1.0f, 0.0f),
        float2( 1.0f, 0.0f),
        float2(-1.0f, 1.0f),
        float2(-1.0f, 1.0f),
        float2( 1.0f, 0.0f),
        float2( 1.0f, 1.0f)
    };
    const float2 corner = kQuad[vertexId % 6u];

    float3 vPosCamRel = float3(0.0f, 0.0f, 0.0f);
    float distToCam = max(uBoltParams.x, 1.0f);

    if (kind >= 1.5f)
    {
        // Volumetric camera-facing radial glow billboard (cloud break or ground/water impact)
        const float3 centerRel = seg.p0AndWidth.xyz - camOrigin;
        distToCam = max(length(centerRel), 1.0f);
        const float3 viewDir = centerRel / distToCam;
        const float3 side = (abs(viewDir.z) < 0.98f)
            ? normalize(cross(float3(0.0f, 0.0f, 1.0f), viewDir))
            : float3(1.0f, 0.0f, 0.0f);
        const float3 up = normalize(cross(viewDir, side));
        const float rad = seg.p0AndWidth.w * (0.85f + 0.35f * env);
        vPosCamRel = centerRel + side * (corner.x * rad) + up * ((corner.y * 2.0f - 1.0f) * rad);
    }
    else
    {
        // Camera-facing 3D lightning ribbon connecting p0 -> p1 with small overlap cap to prevent corner gaps
        const float3 p0Rel = seg.p0AndWidth.xyz - camOrigin;
        const float3 p1Rel = seg.p1AndProgress.xyz - camOrigin;
        const float3 segVec = p1Rel - p0Rel;
        const float segLen = max(length(segVec), 1e-3f);
        const float3 segDir = segVec / segLen;
        const float3 midRel = 0.5f * (p0Rel + p1Rel);
        distToCam = max(length(midRel), 1.0f);
        const float3 viewDir = midRel / distToCam;
        float3 side = cross(segDir, viewDir);
        const float sideLenSq = dot(side, side);
        side = (sideLenSq > 1e-6f) ? (side * rsqrt(sideLenSq)) : float3(1.0f, 0.0f, 0.0f);

        // Enforce minimum screen-space width so distant bolts stay crisp & unbroken without pixel-aliasing
        const float4 midClip = mul(uViewProj, float4(midRel, 1.0f));
        const float clipW = max(abs(midClip.w), 1.0f);
        const float minPx = (kind < 0.5f) ? 4.6f : 2.5f;
        const float minWorldHalfW = clipW * uViewportInvAndRevZ.y * minPx;
        const float halfW = max(seg.p0AndWidth.w, minWorldHalfW) * (0.82f + 0.42f * env);

        const float capOverlap = min(halfW * 0.45f, segLen * 0.25f);
        const float3 endPos = lerp(p0Rel - segDir * capOverlap, p1Rel + segDir * capOverlap, corner.y);
        vPosCamRel = endPos + side * (corner.x * halfW);
    }

    float4 clipPos = mul(uViewProj, float4(vPosCamRel, 1.0f));
    if (clipPos.w > 0.0f)
    {
        // Keep distant storm bolts strictly inside the far clip boundary even at low SL Draw Distance
        // (64-256m) so hardware far-clipping never erases bolts against the sky, while foreground
        // buildings/terrain/trees (depth >> 2e-6) still occlude bolts cleanly in PSLightningBolt.
        if (uViewportInvAndRevZ.z > 0.5f)
        {
            clipPos.z = max(clipPos.z, 2e-6f * clipPos.w);
        }
        else
        {
            clipPos.z = min(clipPos.z, (1.0f - 2e-6f) * clipPos.w);
        }
    }
    o.positionCS = clipPos;
    o.uv = float2(corner.x * 0.5f + 0.5f, corner.y);
    const float fogKeep = lerp(0.62f, 1.0f, exp(-min(distToCam * max(uBoltParams.z, 0.0f) * 0.30f, 3.0f)));
    o.style = float4(env * seg.meta.x * coreBoost, kind, fogKeep, progressT);
    return o;
}

float4 PSLightningBolt(VSLightningOut i) : SV_Target0
{
    const float intensity = i.style.x;
    if (intensity <= 1e-4f)
    {
        discard;
    }

    // Exact scene-depth occlusion against render-res world depth (buildings, roofs, mountains, islands, palms)
    const float2 depthUv = saturate(i.positionCS.xy * uViewportInvAndRevZ.xy);
    const float sceneD = gSceneDepth.SampleLevel(sPointClamp, depthUv, 0.0f);
    if (uViewportInvAndRevZ.z > 0.5f)
    {
        if (i.positionCS.z < sceneD)
        {
            discard;
        }
    }
    else
    {
        if (i.positionCS.z > sceneD)
        {
            discard;
        }
    }

    const float kind = i.style.y;
    const float fogKeep = i.style.z;
    if (kind >= 1.5f)
    {
        // Radial volumetric glow for cloud exit burst (kind==2) or ground/water strike impact (kind==3)
        const float2 p = i.uv * 2.0f - 1.0f;
        const float r = length(p);
        if (r >= 1.0f)
        {
            discard;
        }
        const float falloff = pow(saturate(1.0f - r), (kind > 2.5f) ? 2.8f : 2.1f);
        const float hotCenter = exp(-r * r * 10.0f);
        const float3 glowCol = (kind > 2.5f)
            ? (float3(0.70f, 0.84f, 1.0f) * falloff * 5.5f + float3(1.0f, 0.99f, 1.0f) * hotCenter * 12.0f)
            : (float3(0.42f, 0.56f, 0.96f) * falloff * 2.6f + float3(0.86f, 0.92f, 1.0f) * hotCenter * 3.8f);
        return float4(glowCol * intensity * fogKeep, 0.0f);
    }

    // Plasma bolt ribbon cross-section: blinding white HDR core + electric violet-blue corona + soft halo
    const float d = abs(i.uv.x * 2.0f - 1.0f);
    const float core   = exp(-d * d * 28.0f);
    const float sheath = exp(-d * d * 5.2f);
    const float halo   = pow(saturate(1.0f - d), 2.4f);

    const float3 coreRgb   = float3(1.00f, 0.99f, 1.00f) * (core * 32.0f);
    const float3 sheathRgb = float3(0.48f, 0.74f, 1.00f) * (sheath * 8.5f * fogKeep);
    const float3 haloRgb   = float3(0.32f, 0.48f, 0.98f) * (halo * 2.2f * fogKeep);
    const float3 hdrRgb    = (coreRgb + sheathRgb + haloRgb) * intensity;
    return float4(max(hdrRgb, 0.0f), 0.0f);
}
)";
        return kNativeWeatherLightningHlsl;
    }

    namespace
    {
        constexpr U32 kSnowAtlasDim = 256u;
        constexpr U32 kSnowAtlasMips = 9u; // 256 -> 128 -> 64 -> 32 -> 16 -> 8 -> 4 -> 2 -> 1

        // Deterministic fallback 256x256 2x2 snowflake atlas if weather_snowflakes_atlas.png is missing.
        void buildFallbackSnowAtlas256(std::vector<std::uint8_t>& outPixels) noexcept
        {
            outPixels.assign(static_cast<std::size_t>(kSnowAtlasDim) * kSnowAtlasDim, 0u);
            auto evalFlake = [](int tileIdx, float nx, float ny) noexcept -> float {
                const float r = std::sqrt(nx * nx + ny * ny);
                if (r >= 0.90f) return 0.0f;
                const float border = std::clamp((0.90f - r) / 0.14f, 0.0f, 1.0f);
                if (tileIdx < 2)
                {
                    const float ang = std::atan2(ny, nx);
                    const float sector = 1.04719755f; // pi/3
                    float am = std::fmod(ang + sector * 0.5f + 6.2831853f, sector) - sector * 0.5f;
                    am = std::fabs(am);
                    const float px = r * std::cos(am);
                    const float py = r * std::sin(am);
                    const float armW = (tileIdx == 0) ? 0.065f : 0.115f;
                    const float armD = std::max(0.0f, 1.0f - py / armW) * std::clamp((0.76f - px) / 0.14f, 0.0f, 1.0f);
                    const float core = std::clamp(1.0f - r / ((tileIdx == 0) ? 0.24f : 0.36f), 0.0f, 1.0f);
                    const float halo = std::pow(std::clamp(1.0f - r / 0.80f, 0.0f, 1.0f), 2.2f) * 0.35f;
                    return std::clamp(std::max(armD, core) + halo, 0.0f, 1.0f) * border;
                }
                const float wob = 0.12f * std::sin(nx * 5.0f + float(tileIdx) * 2.1f) * std::cos(ny * 5.0f - 1.3f);
                const float clump = std::pow(std::clamp(1.0f - (r + wob) / 0.72f, 0.0f, 1.0f), 1.55f);
                return clump * border;
            };
            for (U32 y = 0u; y < kSnowAtlasDim; ++y)
            {
                const int ty = (y >= 128u) ? 1 : 0;
                const float ny = (static_cast<float>(y % 128u) + 0.5f) * (2.0f / 128.0f) - 1.0f;
                for (U32 x = 0u; x < kSnowAtlasDim; ++x)
                {
                    const int tx = (x >= 128u) ? 1 : 0;
                    const float nx = (static_cast<float>(x % 128u) + 0.5f) * (2.0f / 128.0f) - 1.0f;
                    const float v = evalFlake(ty * 2 + tx, nx, ny);
                    outPixels[static_cast<std::size_t>(y) * kSnowAtlasDim + x] =
                        static_cast<std::uint8_t>(std::clamp(v * 255.0f + 0.5f, 0.0f, 255.0f));
                }
            }
        }

        // Load LGPL 256x256 snowflake PNG atlas (user settings override -> skins/default/textures -> fallback).
        bool loadSnowAtlasPngTo256R8(std::vector<std::uint8_t>& outPixels) noexcept
        {
            if (!gDirUtilp)
            {
                return false;
            }
            const std::string candidates[2] = {
                gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "weather_snowflakes_atlas.png"),
                gDirUtilp->getExpandedFilename(LL_PATH_SKINS, "default/textures", "weather_snowflakes_atlas.png")
            };
            for (const std::string& path : candidates)
            {
                if (path.empty()) continue;
                try
                {
                    LLPointer<LLImagePNG> pngImg = new LLImagePNG;
                    LLPointer<LLImageRaw> rawImg = new LLImageRaw;
                    if (!pngImg->load(path) || !pngImg->decode(rawImg, 0.0f))
                    {
                        continue;
                    }
                    const U8* src = rawImg->getData();
                    const S32 w = rawImg->getWidth();
                    const S32 h = rawImg->getHeight();
                    const S32 c = rawImg->getComponents();
                    if (!src || w <= 0 || h <= 0 || c <= 0)
                    {
                        continue;
                    }
                    auto sampleAlpha = [src, w, h, c](S32 sx, S32 sy) noexcept -> float {
                        const S32 cx = std::clamp(sx, 0, w - 1);
                        // LLImageRaw stores PNG rows bottom-up (OpenGL convention); flip to top-down D3D12 UV.
                        const S32 cy = std::clamp((h - 1) - sy, 0, h - 1);
                        const U8* p = src + (static_cast<std::size_t>(cy) * static_cast<std::size_t>(w) + static_cast<std::size_t>(cx)) * static_cast<std::size_t>(c);
                        if (c == 4 || c == 2) return static_cast<float>(p[c - 1]) * (1.0f / 255.0f);
                        if (c == 1) return static_cast<float>(p[0]) * (1.0f / 255.0f);
                        return static_cast<float>(std::max({p[0], p[1], p[2]})) * (1.0f / 255.0f);
                    };
                    outPixels.assign(static_cast<std::size_t>(kSnowAtlasDim) * kSnowAtlasDim, 0u);
                    if (w == static_cast<S32>(kSnowAtlasDim) && h == static_cast<S32>(kSnowAtlasDim))
                    {
                        for (U32 y = 0u; y < kSnowAtlasDim; ++y)
                        {
                            for (U32 x = 0u; x < kSnowAtlasDim; ++x)
                            {
                                const float v = sampleAlpha(static_cast<S32>(x), static_cast<S32>(y));
                                outPixels[static_cast<std::size_t>(y) * kSnowAtlasDim + x] =
                                    static_cast<std::uint8_t>(std::clamp(v * 255.0f + 0.5f, 0.0f, 255.0f));
                            }
                        }
                    }
                    else
                    {
                        for (U32 y = 0u; y < kSnowAtlasDim; ++y)
                        {
                            const float fy = ((static_cast<float>(y) + 0.5f) / static_cast<float>(kSnowAtlasDim)) * static_cast<float>(h) - 0.5f;
                            const S32 y0 = static_cast<S32>(std::floor(fy));
                            const float wy = fy - static_cast<float>(y0);
                            for (U32 x = 0u; x < kSnowAtlasDim; ++x)
                            {
                                const float fx = ((static_cast<float>(x) + 0.5f) / static_cast<float>(kSnowAtlasDim)) * static_cast<float>(w) - 0.5f;
                                const S32 x0 = static_cast<S32>(std::floor(fx));
                                const float wx = fx - static_cast<float>(x0);
                                const float v00 = sampleAlpha(x0, y0);
                                const float v10 = sampleAlpha(x0 + 1, y0);
                                const float v01 = sampleAlpha(x0, y0 + 1);
                                const float v11 = sampleAlpha(x0 + 1, y0 + 1);
                                const float v = (v00 * (1.0f - wx) + v10 * wx) * (1.0f - wy) +
                                                (v01 * (1.0f - wx) + v11 * wx) * wy;
                                outPixels[static_cast<std::size_t>(y) * kSnowAtlasDim + x] =
                                    static_cast<std::uint8_t>(std::clamp(v * 255.0f + 0.5f, 0.0f, 255.0f));
                            }
                        }
                    }
                    return true;
                }
                catch (...)
                {
                }
            }
            return false;
        }

        bool ensureAndUploadWeatherSnowAtlasLocked(
            FiredodoD3D12NativeCutoverState& st,
            DirectNativeNextGenState& ng,
            ID3D12GraphicsCommandList* cmdList,
            D3D12FramePerfStats& perf) noexcept
        {
            if (ng.weatherSnowAtlasUploaded && ng.weatherSnowAtlasD3D12 != nullptr)
            {
                return true;
            }
            ID3D12Device* dev = st.directPresentDevice;
            if (!dev || !cmdList)
            {
                return false;
            }

            D3D12_RESOURCE_DESC texDesc = {};
            texDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            texDesc.Width = kSnowAtlasDim;
            texDesc.Height = kSnowAtlasDim;
            texDesc.DepthOrArraySize = 1u;
            texDesc.MipLevels = static_cast<UINT16>(kSnowAtlasMips);
            texDesc.Format = DXGI_FORMAT_R8_UNORM;
            texDesc.SampleDesc.Count = 1u;
            texDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
            texDesc.Flags = D3D12_RESOURCE_FLAG_NONE;

            if (!ng.weatherSnowAtlasD3D12)
            {
                D3D12_HEAP_PROPERTIES defHeap = {};
                defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
                defHeap.CreationNodeMask = 1u;
                defHeap.VisibleNodeMask = 1u;
                if (FAILED(dev->CreateCommittedResource(
                        &defHeap, D3D12_HEAP_FLAG_NONE, &texDesc,
                        D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                        IID_PPV_ARGS(&ng.weatherSnowAtlasD3D12))) ||
                    !ng.weatherSnowAtlasD3D12)
                {
                    return false;
                }
                (void)ng.weatherSnowAtlasD3D12->SetName(L"Firedodo_WeatherSnowflakeAtlas256_R8");
            }

            D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprints[kSnowAtlasMips] = {};
            UINT numRows[kSnowAtlasMips] = {};
            UINT64 rowSizes[kSnowAtlasMips] = {};
            UINT64 totalUploadBytes = 0u;
            dev->GetCopyableFootprints(
                &texDesc, 0u, kSnowAtlasMips, 0u, footprints, numRows, rowSizes, &totalUploadBytes);
            if (totalUploadBytes == 0u)
            {
                return false;
            }

            if (!ng.weatherSnowAtlasUpload)
            {
                D3D12_HEAP_PROPERTIES upHeap = {};
                upHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
                upHeap.CreationNodeMask = 1u;
                upHeap.VisibleNodeMask = 1u;
                D3D12_RESOURCE_DESC upDesc = {};
                upDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                upDesc.Width = totalUploadBytes;
                upDesc.Height = 1u;
                upDesc.DepthOrArraySize = 1u;
                upDesc.MipLevels = 1u;
                upDesc.Format = DXGI_FORMAT_UNKNOWN;
                upDesc.SampleDesc.Count = 1u;
                upDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                if (FAILED(dev->CreateCommittedResource(
                        &upHeap, D3D12_HEAP_FLAG_NONE, &upDesc,
                        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                        IID_PPV_ARGS(&ng.weatherSnowAtlasUpload))) ||
                    !ng.weatherSnowAtlasUpload)
                {
                    return false;
                }
                (void)ng.weatherSnowAtlasUpload->SetName(L"Firedodo_WeatherSnowflakeAtlasUpload");
            }

            std::vector<std::uint8_t> mipBuf;
            if (!loadSnowAtlasPngTo256R8(mipBuf))
            {
                buildFallbackSnowAtlas256(mipBuf);
            }

            void* mapped = nullptr;
            const D3D12_RANGE readNone{0u, 0u};
            if (FAILED(ng.weatherSnowAtlasUpload->Map(0u, &readNone, &mapped)) || !mapped)
            {
                return false;
            }
            auto* dstBase = static_cast<std::uint8_t*>(mapped);
            std::memset(dstBase, 0, static_cast<std::size_t>(totalUploadBytes));

            std::vector<std::uint8_t> curMip = std::move(mipBuf);
            std::vector<std::uint8_t> nextMip;
            U32 curDim = kSnowAtlasDim;
            for (U32 m = 0u; m < kSnowAtlasMips; ++m)
            {
                const auto& fp = footprints[m];
                for (U32 y = 0u; y < curDim; ++y)
                {
                    std::memcpy(
                        dstBase + fp.Offset + static_cast<std::size_t>(y) * fp.Footprint.RowPitch,
                        curMip.data() + static_cast<std::size_t>(y) * curDim,
                        curDim);
                }
                if (m + 1u < kSnowAtlasMips)
                {
                    const U32 nextDim = std::max<U32>(1u, curDim >> 1u);
                    nextMip.resize(static_cast<std::size_t>(nextDim) * nextDim);
                    for (U32 ny = 0u; ny < nextDim; ++ny)
                    {
                        const U32 sy0 = std::min<U32>(ny * 2u, curDim - 1u);
                        const U32 sy1 = std::min<U32>(sy0 + 1u, curDim - 1u);
                        for (U32 nx = 0u; nx < nextDim; ++nx)
                        {
                            const U32 sx0 = std::min<U32>(nx * 2u, curDim - 1u);
                            const U32 sx1 = std::min<U32>(sx0 + 1u, curDim - 1u);
                            const U32 sum =
                                static_cast<U32>(curMip[static_cast<std::size_t>(sy0) * curDim + sx0]) +
                                static_cast<U32>(curMip[static_cast<std::size_t>(sy0) * curDim + sx1]) +
                                static_cast<U32>(curMip[static_cast<std::size_t>(sy1) * curDim + sx0]) +
                                static_cast<U32>(curMip[static_cast<std::size_t>(sy1) * curDim + sx1]);
                            nextMip[static_cast<std::size_t>(ny) * nextDim + nx] =
                                static_cast<std::uint8_t>((sum + 2u) >> 2u);
                        }
                    }
                    curMip.swap(nextMip);
                    curDim = nextDim;
                }
            }
            ng.weatherSnowAtlasUpload->Unmap(0u, nullptr);

            for (U32 m = 0u; m < kSnowAtlasMips; ++m)
            {
                D3D12_TEXTURE_COPY_LOCATION dstLoc = {};
                dstLoc.pResource = ng.weatherSnowAtlasD3D12;
                dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                dstLoc.SubresourceIndex = m;

                D3D12_TEXTURE_COPY_LOCATION srcLoc = {};
                srcLoc.pResource = ng.weatherSnowAtlasUpload;
                srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                srcLoc.PlacedFootprint = footprints[m];

                cmdList->CopyTextureRegion(&dstLoc, 0u, 0u, 0u, &srcLoc, nullptr);
            }

            D3D12_RESOURCE_BARRIER toSrv = {};
            toSrv.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            toSrv.Transition.pResource = ng.weatherSnowAtlasD3D12;
            toSrv.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            toSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
            toSrv.Transition.StateAfter =
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            cmdList->ResourceBarrier(1u, &toSrv);
            ++perf.resourceBarrierCalls;
            ++perf.resourceTransitionsCount;
            ng.weatherSnowAtlasUploaded = true;
            return true;
        }

        constexpr U32 kShelterDim = 512u;
        constexpr float kShelterHalfSpanM = 32.0f;
        constexpr float kShelterTopOffsetM = 96.0f;
        constexpr float kShelterRangeZM = 128.0f;
        // 16-byte GPU-reduced shelter audio stats {underRoof, enclosure, roofDistM, valid} in 256B aligned buffer.
        constexpr U32 kShelterAudioBufBytes = 256u;

        struct ShelterAudioProbeConstsCpu
        {
            S32 camTexX;
            S32 camTexY;
            S32 shelterDim;
            S32 pad0;
            float camZ;
            float topZ;
            float rangeZ;
            float pad1;
        };
        static_assert(sizeof(ShelterAudioProbeConstsCpu) == 32u);

        void harvestShelterAudioReadbackSlot(
            DirectNativeNextGenState& ng,
            U32 slot) noexcept
        {
            const U32 s = slot % 3u;
            if (!ng.weatherShelterReadbackValid[s] || !ng.weatherShelterReadbackMapped[s])
            {
                return;
            }
            const auto* stats = static_cast<const float*>(ng.weatherShelterReadbackMapped[s]);
            const auto* statsU32 = static_cast<const U32*>(ng.weatherShelterReadbackMapped[s]);
            if (statsU32[3] == 0u)
            {
                return;
            }
            const float uRoof = std::isfinite(stats[0]) ? std::clamp(stats[0], 0.0f, 1.0f) : 0.0f;
            const float enc   = std::isfinite(stats[1]) ? std::clamp(stats[1], 0.0f, 1.0f) : 0.0f;
            const float rDist = std::isfinite(stats[2]) ? std::clamp(stats[2], 0.5f, 32.0f) : 32.0f;
            ng.weatherAudioUnderRoof.store(uRoof, std::memory_order_relaxed);
            ng.weatherAudioEnclosure.store(enc, std::memory_order_relaxed);
            ng.weatherAudioRoofDistM.store(rDist, std::memory_order_relaxed);
            firedodo_weather::publishWeatherAudioShelterMetrics(uRoof, enc, rDist);
        }

        struct WeatherPrecipRootCbCpu
        {
            std::array<float, 16> viewProj;
            std::array<float, 4> camOriginAndTime;
            std::array<float, 4> windAndFall;
            std::array<float, 4> rainTintAndSize;
            std::array<float, 4> camVelAndShutter;
            std::array<float, 4> boxSizeAndNearFade;
            std::array<float, 4> snowParams;
            std::array<float, 4> shelterParams;
            std::array<float, 4> frontOriginAndDir;
            std::array<float, 4> frontStateAndFlags;
            std::array<float, 4> viewportInvAndRevZ;
            std::array<float, 4> precipDrift;
        };
        static_assert(sizeof(WeatherPrecipRootCbCpu) == 240u, "WeatherPrecipRootCbCpu must be 60 DWORDs (240B)");

        struct WeatherLightningRootCbCpu
        {
            std::array<float, 16> viewProj;
            std::array<float, 4> camOriginAndAge;
            std::array<float, 4> viewportInvAndRevZ;
            std::array<float, 4> boltParams;
        };
        static_assert(sizeof(WeatherLightningRootCbCpu) == 112u, "WeatherLightningRootCbCpu must be 28 DWORDs (112B)");

        struct LightningSegmentCpu
        {
            float p0[3];
            float width;
            float p1[3];
            float progress;
            float brightness;
            float kind;
            float segId;
            float extra;
        };
        static_assert(sizeof(LightningSegmentCpu) == 48u, "LightningSegmentCpu must match HLSL LightningSegment (48B)");
        constexpr U32 kMaxLightningSegments = 256u;

        // Builds a 3D fractal branched lightning bolt via recursive midpoint displacement (runs once per boltId).
        void buildProceduralLightningSegments(
            U64 boltId,
            const std::array<float, 3>& startWorld,
            const std::array<float, 3>& endWorld,
            bool isCloudToGround,
            std::array<float, 256u * 12u>& outData,
            U32& outCount) noexcept
        {
            outCount = 0u;
            std::uint32_t rng = static_cast<std::uint32_t>(boltId * 2654435761u) ^ 0x9E3779B9u;
            if (rng == 0u) rng = 0x13579BDFu;
            auto nextF = [&rng]() noexcept -> float {
                rng ^= (rng << 13u);
                rng ^= (rng >> 17u);
                rng ^= (rng << 5u);
                return static_cast<float>(rng & 0x00FFFFFFu) * (1.0f / 16777216.0f);
            };
            auto nextSigned = [&nextF]() noexcept -> float {
                return nextF() * 2.0f - 1.0f;
            };

            auto pushSeg = [&](const std::array<float, 3>& a,
                               const std::array<float, 3>& b,
                               float widthM,
                               float progressT,
                               float bright,
                               float kind) noexcept {
                if (outCount >= kMaxLightningSegments) return;
                LightningSegmentCpu s{};
                s.p0[0] = a[0]; s.p0[1] = a[1]; s.p0[2] = a[2]; s.width = widthM;
                s.p1[0] = b[0]; s.p1[1] = b[1]; s.p1[2] = b[2]; s.progress = progressT;
                s.brightness = bright; s.kind = kind; s.segId = static_cast<float>(outCount); s.extra = 0.0f;
                std::memcpy(&outData[static_cast<std::size_t>(outCount) * 12u], &s, sizeof(s));
                ++outCount;
            };

            auto makeOrthonormalBasis = [](const std::array<float, 3>& dir,
                                           std::array<float, 3>& outU,
                                           std::array<float, 3>& outV) noexcept {
                const float ax = std::fabs(dir[0]);
                const float ay = std::fabs(dir[1]);
                const float az = std::fabs(dir[2]);
                const std::array<float, 3> ref = (az < 0.90f)
                    ? std::array<float, 3>{0.0f, 0.0f, 1.0f}
                    : ((ax < ay) ? std::array<float, 3>{1.0f, 0.0f, 0.0f} : std::array<float, 3>{0.0f, 1.0f, 0.0f});
                outU = {
                    dir[1] * ref[2] - dir[2] * ref[1],
                    dir[2] * ref[0] - dir[0] * ref[2],
                    dir[0] * ref[1] - dir[1] * ref[0]};
                const float uLen = std::sqrt(outU[0] * outU[0] + outU[1] * outU[1] + outU[2] * outU[2]);
                if (uLen > 1e-5f)
                {
                    outU[0] /= uLen; outU[1] /= uLen; outU[2] /= uLen;
                }
                else
                {
                    outU = {1.0f, 0.0f, 0.0f};
                }
                outV = {
                    dir[1] * outU[2] - dir[2] * outU[1],
                    dir[2] * outU[0] - dir[0] * outU[2],
                    dir[0] * outU[1] - dir[1] * outU[0]};
            };

            // Recursive midpoint-displacement polyline builder (N = 2^levels segments)
            auto buildDisplacedChain = [&](const std::array<float, 3>& pStart,
                                           const std::array<float, 3>& pEnd,
                                           int levels,
                                           float jitterRatio,
                                           std::vector<std::array<float, 3>>& outPts) {
                const std::size_t nSegs = std::size_t{1u} << static_cast<unsigned>(levels);
                outPts.resize(nSegs + 1u);
                outPts[0] = pStart;
                outPts[nSegs] = pEnd;

                const float dx = pEnd[0] - pStart[0];
                const float dy = pEnd[1] - pStart[1];
                const float dz = pEnd[2] - pStart[2];
                const float span = std::max(std::sqrt(dx * dx + dy * dy + dz * dz), 1.0f);
                const std::array<float, 3> axis = {dx / span, dy / span, dz / span};
                std::array<float, 3> bU{}, bV{};
                makeOrthonormalBasis(axis, bU, bV);

                float amp = span * jitterRatio;
                for (int lv = 0; lv < levels; ++lv)
                {
                    const std::size_t step = nSegs >> static_cast<unsigned>(lv);
                    const std::size_t half = step >> 1u;
                    for (std::size_t i = 0u; i < nSegs; i += step)
                    {
                        const auto& a = outPts[i];
                        const auto& b = outPts[i + step];
                        const float jU = nextSigned() * amp;
                        const float jV = nextSigned() * amp;
                        outPts[i + half] = {
                            0.5f * (a[0] + b[0]) + bU[0] * jU + bV[0] * jV,
                            0.5f * (a[1] + b[1]) + bU[1] * jU + bV[1] * jV,
                            0.5f * (a[2] + b[2]) + bU[2] * jU + bV[2] * jV};
                    }
                    amp *= 0.56f;
                }
            };

            // 1. Main Trunk (32 segments = 5 levels of 3D midpoint displacement)
            std::vector<std::array<float, 3>> trunkPts;
            buildDisplacedChain(startWorld, endWorld, 5, isCloudToGround ? 0.17f : 0.21f, trunkPts);
            const std::size_t trunkSegs = trunkPts.size() - 1u;
            for (std::size_t i = 0u; i < trunkSegs; ++i)
            {
                const float t = static_cast<float>(i) / static_cast<float>(trunkSegs);
                const float w = (isCloudToGround ? 1.15f : 0.95f) * (1.0f - 0.30f * t);
                pushSeg(trunkPts[i], trunkPts[i + 1u], w, t, 1.0f, 0.0f);
            }

            // 2. Primary Branches (5..7 jagged forks sprouting off trunk vertices) + Secondary Twigs
            const float dx = endWorld[0] - startWorld[0];
            const float dy = endWorld[1] - startWorld[1];
            const float dz = endWorld[2] - startWorld[2];
            const float trunkLen = std::max(std::sqrt(dx * dx + dy * dy + dz * dz), 10.0f);
            const std::array<float, 3> trunkDir = {dx / trunkLen, dy / trunkLen, dz / trunkLen};
            std::array<float, 3> tU{}, tV{};
            makeOrthonormalBasis(trunkDir, tU, tV);

            const int numBranches = 5 + static_cast<int>(nextF() * 3.0f); // 5..7 branches
            for (int bi = 0; bi < numBranches; ++bi)
            {
                const std::size_t anchorIdx = 3u + static_cast<std::size_t>(nextF() * 20.0f); // along upper/mid 72%
                const float parentT = static_cast<float>(anchorIdx) / static_cast<float>(trunkSegs);
                const auto& origin = trunkPts[anchorIdx];

                const float ang = nextF() * 6.2831853f;
                const float spread = 0.45f + nextF() * 0.55f;
                const float forwardComp = isCloudToGround ? (0.65f + nextF() * 0.35f) : (0.35f + nextF() * 0.55f);
                std::array<float, 3> bDir = {
                    trunkDir[0] * forwardComp + (tU[0] * std::cos(ang) + tV[0] * std::sin(ang)) * spread,
                    trunkDir[1] * forwardComp + (tU[1] * std::cos(ang) + tV[1] * std::sin(ang)) * spread,
                    trunkDir[2] * forwardComp + (tU[2] * std::cos(ang) + tV[2] * std::sin(ang)) * spread};
                const float bDirLen = std::max(std::sqrt(bDir[0] * bDir[0] + bDir[1] * bDir[1] + bDir[2] * bDir[2]), 1e-4f);
                bDir[0] /= bDirLen; bDir[1] /= bDirLen; bDir[2] /= bDirLen;

                const float bLen = trunkLen * (0.20f + nextF() * 0.28f) * (1.0f - parentT * 0.45f);
                const std::array<float, 3> bEnd = {
                    origin[0] + bDir[0] * bLen,
                    origin[1] + bDir[1] * bLen,
                    std::max(endWorld[2] + 8.0f, origin[2] + bDir[2] * bLen)};

                std::vector<std::array<float, 3>> branchPts;
                buildDisplacedChain(origin, bEnd, 3, 0.22f, branchPts); // 8 segments
                const std::size_t bSegs = branchPts.size() - 1u;
                for (std::size_t si = 0u; si < bSegs; ++si)
                {
                    const float lt = static_cast<float>(si) / static_cast<float>(bSegs);
                    const float prog = std::min(0.99f, parentT + lt * 0.32f);
                    const float w = (0.58f - 0.38f * lt) * (1.0f - 0.25f * parentT);
                    const float br = (0.72f - 0.44f * lt);
                    pushSeg(branchPts[si], branchPts[si + 1u], w, prog, br, 1.0f);
                }

                // Secondary hairline twig off mid-branch for authentic fractal branching
                if ((bi & 1) == 0 && branchPts.size() > 4u)
                {
                    const auto& twOrigin = branchPts[3u];
                    const float twAng = ang + ((nextF() < 0.5f) ? 0.85f : -0.85f);
                    const float twLen = bLen * (0.36f + nextF() * 0.24f);
                    const std::array<float, 3> twEnd = {
                        twOrigin[0] + (trunkDir[0] * 0.55f + tU[0] * std::cos(twAng) * 0.7f + tV[0] * std::sin(twAng) * 0.7f) * twLen,
                        twOrigin[1] + (trunkDir[1] * 0.55f + tU[1] * std::cos(twAng) * 0.7f + tV[1] * std::sin(twAng) * 0.7f) * twLen,
                        std::max(endWorld[2] + 12.0f, twOrigin[2] + trunkDir[2] * twLen * 0.65f)};
                    std::vector<std::array<float, 3>> twPts;
                    buildDisplacedChain(twOrigin, twEnd, 2, 0.24f, twPts); // 4 segments
                    for (std::size_t ti = 0u; ti + 1u < twPts.size(); ++ti)
                    {
                        const float lt = static_cast<float>(ti) / 4.0f;
                        const float prog = std::min(0.99f, parentT + 0.14f + lt * 0.22f);
                        pushSeg(twPts[ti], twPts[ti + 1u], 0.24f - 0.12f * lt, prog, 0.42f - 0.22f * lt, 1.0f);
                    }
                }
            }

            // 3. Volumetric cloud-base exit burst billboard (kind == 2)
            pushSeg(startWorld, startWorld, 72.0f, 0.0f, 1.0f, 2.0f);

            // 4. Volumetric ground/water strike impact flash billboard (kind == 3, CG bolts only)
            if (isCloudToGround)
            {
                const std::array<float, 3> impactPos = {endWorld[0], endWorld[1], endWorld[2] + 6.0f};
                pushSeg(impactPos, impactPos, 34.0f, 1.0f, 1.0f, 3.0f);
            }
        }

        bool ensureDirectNativeWeatherLightningPipelinesLocked(
            FiredodoD3D12NativeCutoverState& st,
            DirectNativeNextGenState& ng) noexcept
        {
            ID3D12Device* dev = st.directPresentDevice;
            if (!dev || ng.weatherLightningInitFailed)
            {
                return false;
            }
            if (ng.weatherLightningRootSig && ng.weatherLightningPsoRgba16 && ng.weatherLightningPsoR11 &&
                ng.weatherLightningSegUpload[0] && ng.weatherLightningSegUpload[1] && ng.weatherLightningSegUpload[2])
            {
                return true;
            }

            if (!ng.weatherLightningRootSig)
            {
                D3D12_DESCRIPTOR_RANGE depthRange = {};
                depthRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
                depthRange.NumDescriptors = 1u; // t0 = gSceneDepth
                depthRange.BaseShaderRegister = 0u;
                depthRange.RegisterSpace = 0u;
                depthRange.OffsetInDescriptorsFromTableStart = 0u;

                D3D12_ROOT_PARAMETER rootParams[3] = {};
                rootParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
                rootParams[0].Constants.ShaderRegister = 0u;
                rootParams[0].Constants.RegisterSpace = 0u;
                rootParams[0].Constants.Num32BitValues = static_cast<UINT>(sizeof(WeatherLightningRootCbCpu) / 4u);
                rootParams[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                rootParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                rootParams[1].DescriptorTable.NumDescriptorRanges = 1u;
                rootParams[1].DescriptorTable.pDescriptorRanges = &depthRange;
                rootParams[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

                rootParams[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
                rootParams[2].Descriptor.ShaderRegister = 1u; // t1 = gSegments StructuredBuffer
                rootParams[2].Descriptor.RegisterSpace = 0u;
                rootParams[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;

                D3D12_STATIC_SAMPLER_DESC pointSamp = {};
                pointSamp.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
                pointSamp.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                pointSamp.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                pointSamp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                pointSamp.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
                pointSamp.MaxLOD = D3D12_FLOAT32_MAX;
                pointSamp.ShaderRegister = 0u;
                pointSamp.RegisterSpace = 0u;
                pointSamp.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

                D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
                rsDesc.NumParameters = 3u;
                rsDesc.pParameters = rootParams;
                rsDesc.NumStaticSamplers = 1u;
                rsDesc.pStaticSamplers = &pointSamp;
                rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

                ID3DBlob* sigBlob = nullptr;
                ID3DBlob* errBlob = nullptr;
                const HRESULT serHr = D3D12SerializeRootSignature(
                    &rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
                if (errBlob) errBlob->Release();
                if (FAILED(serHr) || !sigBlob)
                {
                    if (sigBlob) sigBlob->Release();
                    ng.weatherLightningInitFailed = true;
                    return false;
                }
                const HRESULT rsHr = dev->CreateRootSignature(
                    0u, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(),
                    __uuidof(ID3D12RootSignature), reinterpret_cast<void**>(&ng.weatherLightningRootSig));
                sigBlob->Release();
                if (FAILED(rsHr) || !ng.weatherLightningRootSig)
                {
                    ng.weatherLightningInitFailed = true;
                    return false;
                }
                (void)ng.weatherLightningRootSig->SetName(L"Firedodo_WeatherLightningRootSig_v1");
            }

            std::vector<std::uint8_t> vsBytes;
            std::vector<std::uint8_t> psBytes;
            const char* hlsl = firedodoGetNativeWeatherLightningHlsl();
            if (!compileDirectNativeHlslCached("weather_lightning_vs_v2", hlsl, "VSLightningBolt", "vs_5_0", vsBytes) ||
                !compileDirectNativeHlslCached("weather_lightning_ps_v2", hlsl, "PSLightningBolt", "ps_5_0", psBytes) ||
                vsBytes.empty() || psBytes.empty())
            {
                ng.weatherLightningInitFailed = true;
                return false;
            }

            if (!ng.weatherLightningPsoRgba16 || !ng.weatherLightningPsoR11)
            {
                D3D12_GRAPHICS_PIPELINE_STATE_DESC desc = {};
                desc.pRootSignature = ng.weatherLightningRootSig;
                desc.VS = {vsBytes.data(), vsBytes.size()};
                desc.PS = {psBytes.data(), psBytes.size()};
                desc.SampleMask = UINT_MAX;
                desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
                desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                desc.RasterizerState.DepthClipEnable = TRUE;

                // Pure additive HDR plasma blend (RGB only so worldHdr.a prim-glow mask stays untouched)
                auto& rt0 = desc.BlendState.RenderTarget[0];
                rt0.BlendEnable = TRUE;
                rt0.SrcBlend = D3D12_BLEND_ONE;
                rt0.DestBlend = D3D12_BLEND_ONE;
                rt0.BlendOp = D3D12_BLEND_OP_ADD;
                rt0.SrcBlendAlpha = D3D12_BLEND_ZERO;
                rt0.DestBlendAlpha = D3D12_BLEND_ONE;
                rt0.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                rt0.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_RED | D3D12_COLOR_WRITE_ENABLE_GREEN | D3D12_COLOR_WRITE_ENABLE_BLUE;

                desc.DepthStencilState.DepthEnable = FALSE;
                desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
                desc.DepthStencilState.StencilEnable = FALSE;

                desc.NumRenderTargets = 1u;
                desc.DSVFormat = DXGI_FORMAT_UNKNOWN;
                desc.SampleDesc.Count = 1u;

                if (!ng.weatherLightningPsoRgba16)
                {
                    desc.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
                    if (FAILED(firedodoLoadOrCreateGraphicsPso(
                            dev, L"Firedodo_WeatherLightning_RGBA16F_v2", desc, &ng.weatherLightningPsoRgba16)) ||
                        !ng.weatherLightningPsoRgba16)
                    {
                        ng.weatherLightningInitFailed = true;
                        return false;
                    }
                }
                if (!ng.weatherLightningPsoR11)
                {
                    desc.RTVFormats[0] = DXGI_FORMAT_R11G11B10_FLOAT;
                    if (FAILED(firedodoLoadOrCreateGraphicsPso(
                            dev, L"Firedodo_WeatherLightning_R11G11B10F_v2", desc, &ng.weatherLightningPsoR11)) ||
                        !ng.weatherLightningPsoR11)
                    {
                        ng.weatherLightningInitFailed = true;
                        return false;
                    }
                }
            }

            for (U32 i = 0u; i < 3u; ++i)
            {
                if (!ng.weatherLightningSegUpload[i])
                {
                    D3D12_HEAP_PROPERTIES upHeap = {};
                    upHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
                    upHeap.CreationNodeMask = 1u;
                    upHeap.VisibleNodeMask = 1u;
                    D3D12_RESOURCE_DESC bufDesc = {};
                    bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                    bufDesc.Width = static_cast<UINT64>(kMaxLightningSegments) * sizeof(LightningSegmentCpu);
                    bufDesc.Height = 1u;
                    bufDesc.DepthOrArraySize = 1u;
                    bufDesc.MipLevels = 1u;
                    bufDesc.Format = DXGI_FORMAT_UNKNOWN;
                    bufDesc.SampleDesc.Count = 1u;
                    bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                    if (FAILED(dev->CreateCommittedResource(
                            &upHeap, D3D12_HEAP_FLAG_NONE, &bufDesc,
                            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                            IID_PPV_ARGS(&ng.weatherLightningSegUpload[i]))) ||
                        !ng.weatherLightningSegUpload[i])
                    {
                        ng.weatherLightningInitFailed = true;
                        return false;
                    }
                    (void)ng.weatherLightningSegUpload[i]->SetName(L"Firedodo_WeatherLightningSegUpload");
                    const D3D12_RANGE rr{0u, 0u};
                    if (FAILED(ng.weatherLightningSegUpload[i]->Map(0u, &rr, &ng.weatherLightningSegMapped[i])) ||
                        !ng.weatherLightningSegMapped[i])
                    {
                        ng.weatherLightningInitFailed = true;
                        return false;
                    }
                }
            }
            return true;
        }

        void syncWeatherShelterUnifiedSrvLocked(
            FiredodoD3D12NativeCutoverState& st,
            DirectNativeNextGenState& ng,
            U32 currentFrameSlot) noexcept
        {
            if (!st.directPresentDevice || !st.directPresentSrvMasterHeap || !st.directPresentSrvHeap ||
                st.directPresentSrvDescriptorSize == 0u || !ng.weatherShelterDepthD3D12)
            {
                return;
            }
            const bool masterNeedsUpdate =
                (ng.lastBoundWeatherShelterDepth != ng.weatherShelterDepthD3D12) ||
                (ng.lastBoundWeatherShelterHeap != st.directPresentSrvMasterHeap);
            if (!masterNeedsUpdate)
            {
                return;
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
            srvDesc.Format = DXGI_FORMAT_R32_FLOAT;
            srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srvDesc.Texture2D.MipLevels = 1u;

            D3D12_CPU_DESCRIPTOR_HANDLE masterCpu =
                st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
            masterCpu.ptr += static_cast<SIZE_T>(kDirectNativeWeatherShelterSrvSlot) *
                             st.directPresentSrvDescriptorSize;
            st.directPresentDevice->CreateShaderResourceView(
                ng.weatherShelterDepthD3D12, &srvDesc, masterCpu);
            firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWeatherShelterSrvSlot);

            // Also mirror immediately into the active (retired) frame slot only; never touch in-flight GPU regions.
            const D3D12_CPU_DESCRIPTOR_HANDLE curSlotCpu = unifiedSvCpuHandle(
                st.directPresentSrvHeap,
                st.directPresentSrvDescriptorSize,
                currentFrameSlot % kDirectNativeSrvFrameRegionCount,
                0u,
                kDirectNativeWeatherShelterSrvSlot);
            st.directPresentDevice->CopyDescriptorsSimple(
                1u, curSlotCpu, masterCpu, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

            ng.lastBoundWeatherShelterDepth = ng.weatherShelterDepthD3D12;
            ng.lastBoundWeatherShelterHeap = st.directPresentSrvMasterHeap;
        }

        bool ensureWeatherShelterAudioProbeLocked(
            FiredodoD3D12NativeCutoverState& st,
            DirectNativeNextGenState& ng) noexcept
        {
            ID3D12Device* dev = st.directPresentDevice;
            if (!dev || ng.weatherShelterAudioProbeInitFailed)
            {
                return false;
            }
            if (ng.weatherShelterAudioProbeRootSig &&
                ng.weatherShelterAudioProbePso &&
                ng.weatherShelterAudioStatsD3D12)
            {
                return true;
            }
            if (!ng.weatherShelterAudioStatsD3D12)
            {
                D3D12_HEAP_PROPERTIES defHeap = {};
                defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
                defHeap.CreationNodeMask = 1u;
                defHeap.VisibleNodeMask = 1u;
                D3D12_RESOURCE_DESC bufDesc = {};
                bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                bufDesc.Width = kShelterAudioBufBytes;
                bufDesc.Height = 1u;
                bufDesc.DepthOrArraySize = 1u;
                bufDesc.MipLevels = 1u;
                bufDesc.Format = DXGI_FORMAT_UNKNOWN;
                bufDesc.SampleDesc.Count = 1u;
                bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                bufDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
                if (FAILED(dev->CreateCommittedResource(
                        &defHeap, D3D12_HEAP_FLAG_NONE, &bufDesc,
                        D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr,
                        IID_PPV_ARGS(&ng.weatherShelterAudioStatsD3D12))) ||
                    !ng.weatherShelterAudioStatsD3D12)
                {
                    ng.weatherShelterAudioProbeInitFailed = true;
                    return false;
                }
                (void)ng.weatherShelterAudioStatsD3D12->SetName(L"Firedodo_WeatherShelterAudioStatsUav");
            }
            if (!ng.weatherShelterAudioProbeRootSig)
            {
                D3D12_DESCRIPTOR_RANGE srvRange = {};
                srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
                srvRange.NumDescriptors = 1u;
                srvRange.BaseShaderRegister = 0u;
                srvRange.RegisterSpace = 0u;
                srvRange.OffsetInDescriptorsFromTableStart = 0u;

                D3D12_ROOT_PARAMETER params[3] = {};
                params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
                params[0].Constants.ShaderRegister = 0u;
                params[0].Constants.Num32BitValues = static_cast<UINT>(sizeof(ShelterAudioProbeConstsCpu) / 4u);
                params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                params[1].DescriptorTable.NumDescriptorRanges = 1u;
                params[1].DescriptorTable.pDescriptorRanges = &srvRange;
                params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
                params[2].Descriptor.ShaderRegister = 0u;
                params[2].Descriptor.RegisterSpace = 0u;
                params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
                rsDesc.NumParameters = 3u;
                rsDesc.pParameters = params;

                ID3DBlob* sigBlob = nullptr;
                ID3DBlob* errBlob = nullptr;
                const HRESULT serHr = D3D12SerializeRootSignature(
                    &rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
                if (errBlob) errBlob->Release();
                if (FAILED(serHr) || !sigBlob)
                {
                    if (sigBlob) sigBlob->Release();
                    ng.weatherShelterAudioProbeInitFailed = true;
                    return false;
                }
                const HRESULT rsHr = dev->CreateRootSignature(
                    0u, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(),
                    IID_PPV_ARGS(&ng.weatherShelterAudioProbeRootSig));
                sigBlob->Release();
                if (FAILED(rsHr) || !ng.weatherShelterAudioProbeRootSig)
                {
                    ng.weatherShelterAudioProbeInitFailed = true;
                    return false;
                }
                (void)ng.weatherShelterAudioProbeRootSig->SetName(L"Firedodo_WeatherShelterAudioProbeRootSig");
            }
            if (!ng.weatherShelterAudioProbePso)
            {
                std::vector<std::uint8_t> csBytes;
                const char* hlsl = firedodoGetNativeWeatherShelterAudioProbeHlsl();
                if (!compileDirectNativeHlslCached(
                        "weather_shelter_audio_probe_cs_v1", hlsl,
                        "CSWeatherShelterAudioProbe", "cs_5_0", csBytes) ||
                    csBytes.empty())
                {
                    ng.weatherShelterAudioProbeInitFailed = true;
                    return false;
                }
                D3D12_COMPUTE_PIPELINE_STATE_DESC psoDesc = {};
                psoDesc.pRootSignature = ng.weatherShelterAudioProbeRootSig;
                psoDesc.CS = {csBytes.data(), csBytes.size()};
                if (FAILED(dev->CreateComputePipelineState(&psoDesc, IID_PPV_ARGS(&ng.weatherShelterAudioProbePso))) ||
                    !ng.weatherShelterAudioProbePso)
                {
                    ng.weatherShelterAudioProbeInitFailed = true;
                    return false;
                }
            }
            return true;
        }

        inline float wpSrgbToLinear(float c) noexcept
        {
            const float s = std::isfinite(c) ? std::clamp(c, 0.0f, 1.0f) : 0.0f;
            return (s <= 0.04045f) ? (s / 12.92f) : std::pow((s + 0.055f) / 1.055f, 2.4f);
        }

        inline std::array<float, 16> mulOrthoByAffine4x4(
            const std::array<float, 16>& vp,
            const std::array<float, 16>& m) noexcept
        {
            std::array<float, 16> out{};
            for (std::size_t r = 0u; r < 4u; ++r)
            {
                for (std::size_t c = 0u; c < 4u; ++c)
                {
                    out[r * 4u + c] =
                        vp[r * 4u + 0u] * m[0u * 4u + c] +
                        vp[r * 4u + 1u] * m[1u * 4u + c] +
                        vp[r * 4u + 2u] * m[2u * 4u + c] +
                        vp[r * 4u + 3u] * m[3u * 4u + c];
                }
            }
            return out;
        }
    } // namespace

    bool ensureDirectNativeWeatherShelterResourcesLocked(
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        if (!dev || ng.weatherShelterInitFailed)
        {
            return false;
        }
        if (ng.weatherShelterDepthD3D12 && ng.weatherShelterDsvHeap &&
            ng.weatherShelterSrvHeap && ng.weatherShelterRootSig && ng.weatherShelterPso)
        {
            return true;
        }

        if (!ng.weatherShelterDepthD3D12)
        {
            D3D12_HEAP_PROPERTIES defHeap = {};
            defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
            defHeap.CreationNodeMask = 1u;
            defHeap.VisibleNodeMask = 1u;

            D3D12_RESOURCE_DESC texDesc = {};
            texDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            texDesc.Width = kShelterDim;
            texDesc.Height = kShelterDim;
            texDesc.DepthOrArraySize = 1u;
            texDesc.MipLevels = 1u;
            texDesc.Format = DXGI_FORMAT_R32_TYPELESS;
            texDesc.SampleDesc.Count = 1u;
            texDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
            texDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

            D3D12_CLEAR_VALUE clearVal = {};
            clearVal.Format = DXGI_FORMAT_D32_FLOAT;
            clearVal.DepthStencil.Depth = 1.0f;
            clearVal.DepthStencil.Stencil = 0u;

            if (FAILED(dev->CreateCommittedResource(
                    &defHeap, D3D12_HEAP_FLAG_NONE, &texDesc,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                    &clearVal, __uuidof(ID3D12Resource),
                    reinterpret_cast<void**>(&ng.weatherShelterDepthD3D12))) ||
                !ng.weatherShelterDepthD3D12)
            {
                ng.weatherShelterInitFailed = true;
                return false;
            }
            (void)ng.weatherShelterDepthD3D12->SetName(L"Firedodo_WeatherShelterDepth512");
        }

        if (!ng.weatherShelterDsvHeap)
        {
            D3D12_DESCRIPTOR_HEAP_DESC dsvHeapDesc = {};
            dsvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
            dsvHeapDesc.NumDescriptors = 1u;
            dsvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
            if (FAILED(dev->CreateDescriptorHeap(
                    &dsvHeapDesc, __uuidof(ID3D12DescriptorHeap),
                    reinterpret_cast<void**>(&ng.weatherShelterDsvHeap))) ||
                !ng.weatherShelterDsvHeap)
            {
                ng.weatherShelterInitFailed = true;
                return false;
            }
            D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc = {};
            dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
            dsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
            dsvDesc.Texture2D.MipSlice = 0u;
            dev->CreateDepthStencilView(
                ng.weatherShelterDepthD3D12, &dsvDesc,
                ng.weatherShelterDsvHeap->GetCPUDescriptorHandleForHeapStart());
        }

        if (!ng.weatherShelterSrvHeap)
        {
            D3D12_DESCRIPTOR_HEAP_DESC srvHeapDesc = {};
            srvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            srvHeapDesc.NumDescriptors = 1u;
            srvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            if (FAILED(dev->CreateDescriptorHeap(
                    &srvHeapDesc, __uuidof(ID3D12DescriptorHeap),
                    reinterpret_cast<void**>(&ng.weatherShelterSrvHeap))) ||
                !ng.weatherShelterSrvHeap)
            {
                ng.weatherShelterInitFailed = true;
                return false;
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
            srvDesc.Format = DXGI_FORMAT_R32_FLOAT;
            srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srvDesc.Texture2D.MipLevels = 1u;
            dev->CreateShaderResourceView(
                ng.weatherShelterDepthD3D12, &srvDesc,
                ng.weatherShelterSrvHeap->GetCPUDescriptorHandleForHeapStart());
        }

        if (!ng.weatherShelterRootSig)
        {
            D3D12_ROOT_PARAMETER rootParam = {};
            rootParam.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            rootParam.Constants.ShaderRegister = 0u;
            rootParam.Constants.RegisterSpace = 0u;
            rootParam.Constants.Num32BitValues = 16u;
            rootParam.ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;

            D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
            rsDesc.NumParameters = 1u;
            rsDesc.pParameters = &rootParam;
            rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

            ID3DBlob* sigBlob = nullptr;
            ID3DBlob* errBlob = nullptr;
            const HRESULT serHr = D3D12SerializeRootSignature(
                &rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
            if (errBlob) errBlob->Release();
            if (FAILED(serHr) || !sigBlob)
            {
                if (sigBlob) sigBlob->Release();
                ng.weatherShelterInitFailed = true;
                return false;
            }
            const HRESULT rsHr = dev->CreateRootSignature(
                0u, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(),
                __uuidof(ID3D12RootSignature), reinterpret_cast<void**>(&ng.weatherShelterRootSig));
            sigBlob->Release();
            if (FAILED(rsHr) || !ng.weatherShelterRootSig)
            {
                ng.weatherShelterInitFailed = true;
                return false;
            }
            (void)ng.weatherShelterRootSig->SetName(L"Firedodo_WeatherShelterRootSig");
        }

        if (!ng.weatherShelterPso)
        {
            std::vector<std::uint8_t> vsBytes;
            const char* hlsl = firedodoGetNativeWeatherShelterHlsl();
            if (!compileDirectNativeHlslCached("weather_shelter_vs_v1", hlsl, "VSShelterDepth", "vs_5_0", vsBytes) ||
                vsBytes.empty())
            {
                ng.weatherShelterInitFailed = true;
                return false;
            }
            D3D12_INPUT_ELEMENT_DESC posElem = {};
            posElem.SemanticName = "POSITION";
            posElem.SemanticIndex = 0u;
            posElem.Format = DXGI_FORMAT_R32G32B32_FLOAT;
            posElem.InputSlot = 0u;
            posElem.AlignedByteOffset = 0u;
            posElem.InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;

            D3D12_GRAPHICS_PIPELINE_STATE_DESC desc = {};
            desc.pRootSignature = ng.weatherShelterRootSig;
            desc.VS = {vsBytes.data(), vsBytes.size()};
            desc.InputLayout = {&posElem, 1u};
            desc.SampleMask = UINT_MAX;
            desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE; // Single-sided SL prim roofs block rain/snow
            desc.RasterizerState.DepthClipEnable = TRUE;
            desc.DepthStencilState.DepthEnable = TRUE;
            desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
            desc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
            desc.NumRenderTargets = 0u;
            desc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            desc.SampleDesc.Count = 1u;

            if (FAILED(firedodoLoadOrCreateGraphicsPso(
                    dev, L"Firedodo_WeatherShelterDepth", desc, &ng.weatherShelterPso)) ||
                !ng.weatherShelterPso)
            {
                ng.weatherShelterInitFailed = true;
                return false;
            }
        }

        // Allocate 3-frame ring of tiny 256B readback buffers for zero-stall 16B indoor audio shelter metrics.
        D3D12_HEAP_PROPERTIES rbHeap = {};
        rbHeap.Type = D3D12_HEAP_TYPE_READBACK;
        rbHeap.CreationNodeMask = 1u;
        rbHeap.VisibleNodeMask = 1u;
        D3D12_RESOURCE_DESC rbDesc = {};
        rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rbDesc.Width = kShelterAudioBufBytes;
        rbDesc.Height = 1u;
        rbDesc.DepthOrArraySize = 1u;
        rbDesc.MipLevels = 1u;
        rbDesc.Format = DXGI_FORMAT_UNKNOWN;
        rbDesc.SampleDesc.Count = 1u;
        rbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        for (U32 i = 0u; i < 3u; ++i)
        {
            if (!ng.weatherShelterReadback[i])
            {
                if (SUCCEEDED(dev->CreateCommittedResource(
                        &rbHeap, D3D12_HEAP_FLAG_NONE, &rbDesc,
                        D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                        IID_PPV_ARGS(&ng.weatherShelterReadback[i]))) &&
                    ng.weatherShelterReadback[i])
                {
                    (void)ng.weatherShelterReadback[i]->SetName(L"Firedodo_WeatherShelterAudioReadback");
                    D3D12_RANGE fullRange{0u, kShelterAudioBufBytes};
                    if (FAILED(ng.weatherShelterReadback[i]->Map(0u, &fullRange, &ng.weatherShelterReadbackMapped[i])))
                    {
                        ng.weatherShelterReadbackMapped[i] = nullptr;
                    }
                }
            }
        }
        return true;
    }

    void firedodoGetWeatherAudioShelterMetrics(
        float& outUnderRoof,
        float& outEnclosure,
        float& outRoofDistM) noexcept
    {
        auto& ng = nextGenState();
        if (!ng.weatherShelterValid)
        {
            outUnderRoof = 0.0f;
            outEnclosure = 0.0f;
            outRoofDistM = 32.0f;
            return;
        }
        outUnderRoof = ng.weatherAudioUnderRoof.load(std::memory_order_relaxed);
        outEnclosure = ng.weatherAudioEnclosure.load(std::memory_order_relaxed);
        outRoofDistM = ng.weatherAudioRoofDistM.load(std::memory_order_relaxed);
    }

    bool recordDirectNativeWeatherShelterPassLocked(
        const DirectNativeWeatherShelterContext& ctx) noexcept
    {
        if (!ctx.cmdList || !ctx.activeDraws || ctx.activeDrawCount == 0u)
        {
            return false;
        }
        if (!ensureDirectNativeWeatherShelterResourcesLocked(ctx.st, ctx.ng))
        {
            return false;
        }
        syncWeatherShelterUnifiedSrvLocked(ctx.st, ctx.ng, ctx.frameSlot);

        // Texel-snapped 64x64m anchor (0.125m texel grid) to prevent swimming shelter edges while moving.
        const float snapX = std::floor(ctx.camOrigin[0] * 8.0f) * 0.125f;
        const float snapY = std::floor(ctx.camOrigin[1] * 8.0f) * 0.125f;
        const float snapZ = std::floor(ctx.camOrigin[2] * 2.0f) * 0.5f;

        const float dx = snapX - ctx.ng.weatherShelterAnchorWorld[0];
        const float dy = snapY - ctx.ng.weatherShelterAnchorWorld[1];
        const float dz = snapZ - ctx.ng.weatherShelterAnchorWorld[2];
        const bool movedEnough = (dx * dx + dy * dy >= 0.25f) || (std::fabs(dz) >= 1.0f);
        const bool periodicDue = (ctx.frameIndex - ctx.ng.weatherShelterLastUpdateFrame >= 12u);

        if (ctx.ng.weatherShelterValid && !ctx.worldTeleported && !movedEnough && !periodicDue)
        {
            harvestShelterAudioReadbackSlot(ctx.ng, ctx.frameSlot % 3u);
            return true;
        }

        const float topZ = snapZ + kShelterTopOffsetM;
        const float offX = snapX - ctx.camOrigin[0];
        const float offY = snapY - ctx.camOrigin[1];
        const float topCamRelZ = topZ - ctx.camOrigin[2];
        const float invHalfSpan = 1.0f / kShelterHalfSpanM;
        const float invRangeZ = 1.0f / kShelterRangeZM;

        const std::array<float, 16> orthoTopDown = {
            invHalfSpan, 0.0f,         0.0f,       -offX * invHalfSpan,
            0.0f,        invHalfSpan,  0.0f,       -offY * invHalfSpan,
            0.0f,        0.0f,        -invRangeZ,   topCamRelZ * invRangeZ,
            0.0f,        0.0f,         0.0f,        1.0f
        };

        constexpr D3D12_RESOURCE_STATES kShelterSrvState =
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

        D3D12_RESOURCE_BARRIER toWrite = {};
        toWrite.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        toWrite.Transition.pResource = ctx.ng.weatherShelterDepthD3D12;
        toWrite.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        toWrite.Transition.StateBefore = kShelterSrvState;
        toWrite.Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
        ctx.cmdList->ResourceBarrier(1u, &toWrite);
        ++ctx.perf.resourceBarrierCalls;
        ++ctx.perf.resourceTransitionsCount;

        const D3D12_CPU_DESCRIPTOR_HANDLE shelterDsv =
            ctx.ng.weatherShelterDsvHeap->GetCPUDescriptorHandleForHeapStart();
        D3D12_VIEWPORT vp = {};
        vp.Width = static_cast<float>(kShelterDim);
        vp.Height = static_cast<float>(kShelterDim);
        vp.MinDepth = 0.0f;
        vp.MaxDepth = 1.0f;
        const D3D12_RECT sc = {0, 0, static_cast<LONG>(kShelterDim), static_cast<LONG>(kShelterDim)};

        ctx.cmdList->ClearDepthStencilView(shelterDsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0u, 0u, nullptr);
        ctx.cmdList->OMSetRenderTargets(0u, nullptr, FALSE, &shelterDsv);
        ctx.cmdList->RSSetViewports(1u, &vp);
        ctx.cmdList->RSSetScissorRects(1u, &sc);
        ctx.cmdList->SetGraphicsRootSignature(ctx.ng.weatherShelterRootSig);
        ctx.cmdList->SetPipelineState(ctx.ng.weatherShelterPso);
        ctx.cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ++ctx.perf.psoSwitchCount;

        int boundArena = -1;
        for (std::size_t di = 0u; di < ctx.activeDrawCount; ++di)
        {
            const auto& draw = ctx.activeDraws[di];
            if (draw.indexCount < 3u)
            {
                continue;
            }
            // Skip rigged avatars, water, water exclusion volumes, particles, HUD attachments, and hidden draws.
            const bool isRigged =
                ((draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u) ||
                (draw.riggedAvatarId != 0u) ||
                draw.hasRiggedSortAnchor ||
                ((draw.materialFlags & 128u) != 0u);
            if (isRigged ||
                draw.isWater || draw.pipelineKind == 3u ||
                draw.isWaterExclusion || draw.isParticle ||
                draw.isHudAttachment || draw.hideInMainCameraView)
            {
                continue;
            }
            // Keep solid opaque geometry (roofs, ceilings, overhangs, terrain) and tinted glass skylights,
            // while skipping alpha-masked foliage cards and invisible TEXTURE_TRANSPARENT prim boxes.
            const bool isSolidOpaque = (draw.pipelineKind == 0u);
            const bool isTintedGlassRoof =
                (draw.pipelineKind == 2u) &&
                (draw.blendMode == 0u) &&
                ((draw.materialFlags & kMatFlagUnlitFullbright) == 0u) &&
                (draw.baseColor[3] >= 0.15f && draw.baseColor[3] <= 0.92f);
            if (!isSolidOpaque && !isTintedGlassRoof)
            {
                continue;
            }

            const int arena = draw.useStaticArena ? 1 : 0;
            const std::size_t idxEnd =
                static_cast<std::size_t>(draw.firstIndex) + static_cast<std::size_t>(draw.indexCount);
            if (arena == 1)
            {
                if (!ctx.staticBuffersReady || idxEnd > ctx.staticMaxIdxCount)
                {
                    continue;
                }
            }
            else
            {
                if (!ctx.dynamicBuffersReady || idxEnd > ctx.dynamicMaxIdxCount)
                {
                    continue;
                }
            }

            const auto& m = draw.worldMatrixCamRel;
            // Coarse AABB cull against the 64x64x128m top-down shelter box when valid local bounds exist.
            const float hx = draw.worldHalfExtents[0];
            const float hy = draw.worldHalfExtents[1];
            const float hz = draw.worldHalfExtents[2];
            if (!draw.isTerrain && draw.hasLocalCenter && (hx + hy + hz) > 0.001f)
            {
                const float lx = draw.localCenter[0];
                const float ly = draw.localCenter[1];
                const float lz = draw.localCenter[2];
                const float dcx = m[0] * lx + m[1] * ly + m[2] * lz + m[3];
                const float dcy = m[4] * lx + m[5] * ly + m[6] * lz + m[7];
                const float dcz = m[8] * lx + m[9] * ly + m[10] * lz + m[11];
                if (std::fabs(dcx - offX) > (kShelterHalfSpanM + hx + 2.0f) ||
                    std::fabs(dcy - offY) > (kShelterHalfSpanM + hy + 2.0f) ||
                    (dcz + hz) < (topCamRelZ - kShelterRangeZM - 2.0f) ||
                    (dcz - hz) > (topCamRelZ + 2.0f))
                {
                    continue;
                }
            }

            if (boundArena != arena)
            {
                ctx.cmdList->IASetVertexBuffers(0u, 1u, (arena == 1) ? &ctx.staticVbv : &ctx.dynamicVbv);
                ctx.cmdList->IASetIndexBuffer((arena == 1) ? &ctx.staticIbv : &ctx.dynamicIbv);
                boundArena = arena;
            }

            const auto mvp = mulOrthoByAffine4x4(orthoTopDown, m);
            ctx.cmdList->SetGraphicsRoot32BitConstants(0u, 16u, mvp.data(), 0u);
            ctx.cmdList->DrawIndexedInstanced(
                draw.indexCount,
                1u,
                draw.firstIndex,
                draw.baseVertex,
                0u);
            ++ctx.perf.drawIndexedCount;
        }

        // Transition shelter depth map back to SRV before any compute probe or opaque/precip sampling.
        D3D12_RESOURCE_BARRIER toSrv = {};
        toSrv.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        toSrv.Transition.pResource = ctx.ng.weatherShelterDepthD3D12;
        toSrv.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        toSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
        toSrv.Transition.StateAfter = kShelterSrvState;
        ctx.cmdList->ResourceBarrier(1u, &toSrv);
        ++ctx.perf.resourceBarrierCalls;
        ++ctx.perf.resourceTransitionsCount;

        // Harvest the retired readback slot from 3 frames ago (guaranteed GPU-complete -> 0.00 ms stall!)
        const U32 rbSlot = ctx.frameSlot % 3u;
        harvestShelterAudioReadbackSlot(ctx.ng, rbSlot);

        // Run a 1-thread compute shader over the SRV shelter map and copy 16B stats to READBACK
        // (100% D3D12-legal: zero depth-stencil CopyTextureRegion sub-box violations).
        if (ctx.ng.weatherShelterReadback[rbSlot] != nullptr &&
            ctx.st.directPresentSrvHeap != nullptr &&
            ctx.st.directPresentSrvDescriptorSize != 0u &&
            ensureWeatherShelterAudioProbeLocked(ctx.st, ctx.ng))
        {
            const float invTexel = static_cast<float>(kShelterDim) / (2.0f * kShelterHalfSpanM);
            const S32 camTexX = std::clamp(
                static_cast<S32>(std::floor((ctx.camOrigin[0] - snapX) * invTexel)) + static_cast<S32>(kShelterDim / 2u),
                0,
                static_cast<S32>(kShelterDim - 1u));
            const S32 camTexY = std::clamp(
                static_cast<S32>(std::floor((snapY - ctx.camOrigin[1]) * invTexel)) + static_cast<S32>(kShelterDim / 2u),
                0,
                static_cast<S32>(kShelterDim - 1u));

            const ShelterAudioProbeConstsCpu probeConsts{
                camTexX, camTexY, static_cast<S32>(kShelterDim), 0,
                ctx.camOrigin[2], topZ, kShelterRangeZM, 0.0f};
            const D3D12_GPU_DESCRIPTOR_HANDLE shelterSrvGpu = unifiedSvGpuHandle(
                ctx.st.directPresentSrvHeap,
                ctx.st.directPresentSrvDescriptorSize,
                ctx.frameSlot % kDirectNativeSrvFrameRegionCount,
                0u,
                kDirectNativeWeatherShelterSrvSlot);

            ctx.cmdList->SetComputeRootSignature(ctx.ng.weatherShelterAudioProbeRootSig);
            ctx.cmdList->SetPipelineState(ctx.ng.weatherShelterAudioProbePso);
            ctx.cmdList->SetComputeRoot32BitConstants(
                0u, static_cast<UINT>(sizeof(ShelterAudioProbeConstsCpu) / 4u), &probeConsts, 0u);
            ctx.cmdList->SetComputeRootDescriptorTable(1u, shelterSrvGpu);
            ctx.cmdList->SetComputeRootUnorderedAccessView(
                2u, ctx.ng.weatherShelterAudioStatsD3D12->GetGPUVirtualAddress());
            ctx.cmdList->Dispatch(1u, 1u, 1u);

            D3D12_RESOURCE_BARRIER statsToCopy = {};
            statsToCopy.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            statsToCopy.Transition.pResource = ctx.ng.weatherShelterAudioStatsD3D12;
            statsToCopy.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            statsToCopy.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            statsToCopy.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
            ctx.cmdList->ResourceBarrier(1u, &statsToCopy);

            ctx.cmdList->CopyBufferRegion(
                ctx.ng.weatherShelterReadback[rbSlot], 0u,
                ctx.ng.weatherShelterAudioStatsD3D12, 0u, 16u);
            ctx.ng.weatherShelterReadbackValid[rbSlot] = true;

            D3D12_RESOURCE_BARRIER statsToUav = statsToCopy;
            statsToUav.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
            statsToUav.Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            ctx.cmdList->ResourceBarrier(1u, &statsToUav);
            ctx.perf.resourceBarrierCalls += 2u;
            ctx.perf.resourceTransitionsCount += 2u;
        }

        ctx.ng.weatherShelterAnchorWorld = {snapX, snapY, snapZ};
        ctx.ng.weatherShelterLastUpdateFrame = ctx.frameIndex;
        ctx.ng.weatherShelterValid = true;
        return true;
    }

    bool ensureDirectNativeWeatherPrecipPipelinesLocked(
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        if (!dev || ng.weatherPrecipInitFailed)
        {
            return false;
        }
        if (ng.weatherPrecipRootSig && ng.weatherPrecipPsoStdZ && ng.weatherPrecipPsoRevZ)
        {
            return true;
        }

        if (!ng.weatherPrecipRootSig)
        {
            D3D12_DESCRIPTOR_RANGE srvRange = {};
            srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            srvRange.NumDescriptors = 3u; // t0 = gShelterDepth, t1 = gSceneDepth, t2 = gSnowAtlas
            srvRange.BaseShaderRegister = 0u;
            srvRange.RegisterSpace = 0u;
            srvRange.OffsetInDescriptorsFromTableStart = 0u;

            D3D12_ROOT_PARAMETER rootParams[2] = {};
            rootParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            rootParams[0].Constants.ShaderRegister = 0u;
            rootParams[0].Constants.RegisterSpace = 0u;
            rootParams[0].Constants.Num32BitValues = static_cast<UINT>(sizeof(WeatherPrecipRootCbCpu) / 4u);
            rootParams[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            rootParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            rootParams[1].DescriptorTable.NumDescriptorRanges = 1u;
            rootParams[1].DescriptorTable.pDescriptorRanges = &srvRange;
            rootParams[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_STATIC_SAMPLER_DESC staticSamps[2] = {};
            staticSamps[0].Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
            staticSamps[0].AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            staticSamps[0].AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            staticSamps[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            staticSamps[0].ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
            staticSamps[0].MaxLOD = D3D12_FLOAT32_MAX;
            staticSamps[0].ShaderRegister = 0u;
            staticSamps[0].RegisterSpace = 0u;
            staticSamps[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            // s1: Trilinear clamp with MaxLOD = 7.0 (2x2 mip = 1 texel per quadrant) -> zero cross-tile atlas bleed!
            staticSamps[1].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
            staticSamps[1].AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            staticSamps[1].AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            staticSamps[1].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            staticSamps[1].ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
            staticSamps[1].MinLOD = 0.0f;
            staticSamps[1].MaxLOD = 7.0f;
            staticSamps[1].ShaderRegister = 1u;
            staticSamps[1].RegisterSpace = 0u;
            staticSamps[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
            rsDesc.NumParameters = 2u;
            rsDesc.pParameters = rootParams;
            rsDesc.NumStaticSamplers = 2u;
            rsDesc.pStaticSamplers = staticSamps;
            rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

            ID3DBlob* sigBlob = nullptr;
            ID3DBlob* errBlob = nullptr;
            const HRESULT serHr = D3D12SerializeRootSignature(
                &rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
            if (errBlob) errBlob->Release();
            if (FAILED(serHr) || !sigBlob)
            {
                if (sigBlob) sigBlob->Release();
                ng.weatherPrecipInitFailed = true;
                return false;
            }
            const HRESULT rsHr = dev->CreateRootSignature(
                0u, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(),
                __uuidof(ID3D12RootSignature), reinterpret_cast<void**>(&ng.weatherPrecipRootSig));
            sigBlob->Release();
            if (FAILED(rsHr) || !ng.weatherPrecipRootSig)
            {
                ng.weatherPrecipInitFailed = true;
                return false;
            }
            (void)ng.weatherPrecipRootSig->SetName(L"Firedodo_WeatherPrecipRootSig_v4");
        }

        std::vector<std::uint8_t> vsBytes;
        std::vector<std::uint8_t> psBytes;
        const char* hlsl = firedodoGetNativeWeatherPrecipHlsl();
        if (!compileDirectNativeHlslCached("weather_precip_vs_v6", hlsl, "VSWeatherPrecip", "vs_5_0", vsBytes) ||
            !compileDirectNativeHlslCached("weather_precip_ps_v4", hlsl, "PSWeatherPrecip", "ps_5_0", psBytes) ||
            vsBytes.empty() || psBytes.empty())
        {
            ng.weatherPrecipInitFailed = true;
            return false;
        }

        if (!ng.weatherPrecipPsoStdZ || !ng.weatherPrecipPsoRevZ)
        {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC desc = {};
            desc.pRootSignature = ng.weatherPrecipRootSig;
            desc.VS = {vsBytes.data(), vsBytes.size()};
            desc.PS = {psBytes.data(), psBytes.size()};
            desc.SampleMask = UINT_MAX;
            desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            desc.RasterizerState.DepthClipEnable = TRUE;

            desc.BlendState.AlphaToCoverageEnable = FALSE;
            desc.BlendState.IndependentBlendEnable = FALSE;
            auto& rt0 = desc.BlendState.RenderTarget[0];
            rt0.BlendEnable = TRUE;
            rt0.SrcBlend = D3D12_BLEND_SRC_ALPHA;
            rt0.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
            rt0.BlendOp = D3D12_BLEND_OP_ADD;
            rt0.SrcBlendAlpha = D3D12_BLEND_ZERO;
            rt0.DestBlendAlpha = D3D12_BLEND_ONE;
            rt0.BlendOpAlpha = D3D12_BLEND_OP_ADD;
            rt0.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

            // Software depth occlusion against gSceneDepth in PSWeatherPrecip handles both
            // native (R16G16B16A16_FLOAT) and DLSS/TAA upscaled (R11G11B10_FLOAT) HDR targets.
            desc.DepthStencilState.DepthEnable = FALSE;
            desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
            desc.DepthStencilState.StencilEnable = FALSE;

            desc.NumRenderTargets = 1u;
            desc.DSVFormat = DXGI_FORMAT_UNKNOWN;
            desc.SampleDesc.Count = 1u;

            if (!ng.weatherPrecipPsoStdZ)
            {
                desc.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
                if (FAILED(firedodoLoadOrCreateGraphicsPso(
                        dev, L"Firedodo_WeatherPrecipPostDlss_RGBA16F_v7", desc, &ng.weatherPrecipPsoStdZ)) ||
                    !ng.weatherPrecipPsoStdZ)
                {
                    ng.weatherPrecipInitFailed = true;
                    return false;
                }
            }
            if (!ng.weatherPrecipPsoRevZ)
            {
                desc.RTVFormats[0] = DXGI_FORMAT_R11G11B10_FLOAT;
                if (FAILED(firedodoLoadOrCreateGraphicsPso(
                        dev, L"Firedodo_WeatherPrecipPostDlss_R11G11B10F_v7", desc, &ng.weatherPrecipPsoRevZ)) ||
                    !ng.weatherPrecipPsoRevZ)
                {
                    ng.weatherPrecipInitFailed = true;
                    return false;
                }
            }
        }
        return true;
    }

    bool recordDirectNativeWeatherPrecipPassLocked(
        const DirectNativeWeatherPrecipContext& ctx) noexcept
    {
        const bool wantPrecip = ctx.weatherSnap.hasPrecipitation();
        const bool wantLightning = ctx.weatherSnap.hasActiveLightningBolt();
        if (!ctx.cmdList || (!wantPrecip && !wantLightning) ||
            !ctx.sceneDepthRes || ctx.targetWidth == 0u || ctx.targetHeight == 0u ||
            !ctx.st.directPresentDevice || !ctx.st.directPresentSrvHeap ||
            ctx.st.directPresentSrvDescriptorSize == 0u)
        {
            return false;
        }

        bool canDrawPrecip = false;
        ID3D12PipelineState* precipPso = nullptr;
        U32 rainCount = 0u;
        U32 snowCount = 0u;
        U32 totalCount = 0u;
        if (wantPrecip && ensureDirectNativeWeatherPrecipPipelinesLocked(ctx.st, ctx.ng))
        {
            precipPso = (ctx.targetRtvFormat == DXGI_FORMAT_R11G11B10_FLOAT)
                ? ctx.ng.weatherPrecipPsoRevZ
                : ctx.ng.weatherPrecipPsoStdZ;
            const float rainIntensity = std::clamp(ctx.weatherSnap.rainIntensity, 0.0f, 1.0f);
            const float snowIntensity = std::clamp(ctx.weatherSnap.snowIntensity, 0.0f, 1.0f);
            rainCount = (rainIntensity > 1e-3f)
                ? std::clamp(static_cast<U32>(1200.0f + rainIntensity * 14800.0f), 256u, 16000u)
                : 0u;
            snowCount = (snowIntensity > 1e-3f)
                ? std::clamp(static_cast<U32>(1200.0f + snowIntensity * 16800.0f), 256u, 18000u)
                : 0u;
            totalCount = rainCount + snowCount;
            canDrawPrecip = (precipPso != nullptr && ctx.ng.weatherPrecipRootSig != nullptr && totalCount > 0u);
        }

        bool canDrawLightning = false;
        ID3D12PipelineState* lightningPso = nullptr;
        if (wantLightning && ensureDirectNativeWeatherLightningPipelinesLocked(ctx.st, ctx.ng))
        {
            lightningPso = (ctx.targetRtvFormat == DXGI_FORMAT_R11G11B10_FLOAT)
                ? ctx.ng.weatherLightningPsoR11
                : ctx.ng.weatherLightningPsoRgba16;
            if (ctx.ng.weatherLightningCachedBoltId != ctx.weatherSnap.lightningBoltId)
            {
                buildProceduralLightningSegments(
                    ctx.weatherSnap.lightningBoltId,
                    ctx.weatherSnap.lightningStartWorld,
                    ctx.weatherSnap.lightningEndWorld,
                    ctx.weatherSnap.lightningIsCloudToGround,
                    ctx.ng.weatherLightningCachedSegData,
                    ctx.ng.weatherLightningCachedSegCount);
                ctx.ng.weatherLightningCachedBoltId = ctx.weatherSnap.lightningBoltId;
            }
            const U32 slotIdx = ctx.frameSlot % 3u;
            if (lightningPso && ctx.ng.weatherLightningRootSig &&
                ctx.ng.weatherLightningCachedSegCount > 0u &&
                ctx.ng.weatherLightningSegMapped[slotIdx] != nullptr)
            {
                std::memcpy(
                    ctx.ng.weatherLightningSegMapped[slotIdx],
                    ctx.ng.weatherLightningCachedSegData.data(),
                    static_cast<std::size_t>(ctx.ng.weatherLightningCachedSegCount) * sizeof(LightningSegmentCpu));
                canDrawLightning = true;
            }
        }

        if (!canDrawPrecip && !canDrawLightning)
        {
            return false;
        }

        const bool useShelter =
            canDrawPrecip &&
            ctx.weatherSnap.shelterOcclusionEnabled &&
            ctx.ng.weatherShelterValid &&
            ctx.ng.weatherShelterDepthD3D12 != nullptr;

        ID3D12Resource* const shelterTex = useShelter
            ? ctx.ng.weatherShelterDepthD3D12
            : nullptr;

        ID3D12Resource* snowAtlasTex = nullptr;
        if (canDrawPrecip)
        {
            const bool snowAtlasReady = ensureAndUploadWeatherSnowAtlasLocked(ctx.st, ctx.ng, ctx.cmdList, ctx.perf);
            snowAtlasTex = snowAtlasReady ? ctx.ng.weatherSnowAtlasD3D12 : nullptr;
        }

        const D3D12_CPU_DESCRIPTOR_HANDLE srv0Cpu = unifiedSvCpuHandle(
            ctx.st.directPresentSrvHeap,
            ctx.st.directPresentSrvDescriptorSize,
            ctx.frameSlot,
            kUnifiedPostPassesBase + kUnifiedWeatherPrecipOffset,
            0u);
        const D3D12_CPU_DESCRIPTOR_HANDLE srv1Cpu = unifiedSvCpuHandle(
            ctx.st.directPresentSrvHeap,
            ctx.st.directPresentSrvDescriptorSize,
            ctx.frameSlot,
            kUnifiedPostPassesBase + kUnifiedWeatherPrecipOffset,
            1u);
        const D3D12_CPU_DESCRIPTOR_HANDLE srv2Cpu = unifiedSvCpuHandle(
            ctx.st.directPresentSrvHeap,
            ctx.st.directPresentSrvDescriptorSize,
            ctx.frameSlot,
            kUnifiedPostPassesBase + kUnifiedWeatherPrecipOffset,
            2u);
        const D3D12_GPU_DESCRIPTOR_HANDLE srvGpuBase = unifiedSvGpuHandle(
            ctx.st.directPresentSrvHeap,
            ctx.st.directPresentSrvDescriptorSize,
            ctx.frameSlot,
            kUnifiedPostPassesBase + kUnifiedWeatherPrecipOffset,
            0u);
        const D3D12_GPU_DESCRIPTOR_HANDLE depthSrvGpu = unifiedSvGpuHandle(
            ctx.st.directPresentSrvHeap,
            ctx.st.directPresentSrvDescriptorSize,
            ctx.frameSlot,
            kUnifiedPostPassesBase + kUnifiedWeatherPrecipOffset,
            1u);

        D3D12_SHADER_RESOURCE_VIEW_DESC depthSrv = {};
        depthSrv.Format = DXGI_FORMAT_R32_FLOAT;
        depthSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        depthSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        depthSrv.Texture2D.MipLevels = 1u;
        ctx.st.directPresentDevice->CreateShaderResourceView(shelterTex, &depthSrv, srv0Cpu);
        ctx.st.directPresentDevice->CreateShaderResourceView(ctx.sceneDepthRes, &depthSrv, srv1Cpu);

        D3D12_SHADER_RESOURCE_VIEW_DESC snowSrv = {};
        snowSrv.Format = DXGI_FORMAT_R8_UNORM;
        snowSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        snowSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        snowSrv.Texture2D.MostDetailedMip = 0u;
        snowSrv.Texture2D.MipLevels = kSnowAtlasMips;
        ctx.st.directPresentDevice->CreateShaderResourceView(snowAtlasTex, &snowSrv, srv2Cpu);

        constexpr D3D12_RESOURCE_STATES kPrecipDepthSrv =
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        D3D12_RESOURCE_BARRIER depthToSrv = {};
        depthToSrv.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        depthToSrv.Transition.pResource = ctx.sceneDepthRes;
        depthToSrv.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        depthToSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
        depthToSrv.Transition.StateAfter = kPrecipDepthSrv;
        ctx.cmdList->ResourceBarrier(1u, &depthToSrv);
        ++ctx.perf.resourceBarrierCalls;
        ++ctx.perf.resourceTransitionsCount;

        D3D12_VIEWPORT vp = {};
        vp.Width = static_cast<float>(ctx.targetWidth);
        vp.Height = static_cast<float>(ctx.targetHeight);
        vp.MinDepth = 0.0f;
        vp.MaxDepth = 1.0f;
        const D3D12_RECT sc = {0, 0, static_cast<LONG>(ctx.targetWidth), static_cast<LONG>(ctx.targetHeight)};

        ctx.cmdList->OMSetRenderTargets(1u, &ctx.hdrRtv, FALSE, nullptr);
        ctx.cmdList->RSSetViewports(1u, &vp);
        ctx.cmdList->RSSetScissorRects(1u, &sc);
        ctx.cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

        // Draw 3D forked animated lightning bolt BEFORE near-camera rain streaks so foreground rain sits in front of the bolt
        if (canDrawLightning)
        {
            const U32 slotIdx = ctx.frameSlot % 3u;
            const std::uint32_t seedHash = static_cast<std::uint32_t>((ctx.weatherSnap.lightningBoltId * 2654435761u) & 0xFFFFu);
            WeatherLightningRootCbCpu lcb{};
            lcb.viewProj = ctx.viewProj;
            lcb.camOriginAndAge = {
                ctx.camOrigin[0], ctx.camOrigin[1], ctx.camOrigin[2],
                ctx.weatherSnap.lightningAgeSec};
            lcb.viewportInvAndRevZ = {
                1.0f / static_cast<float>(ctx.targetWidth),
                1.0f / static_cast<float>(ctx.targetHeight),
                ctx.reverseZ ? 1.0f : 0.0f,
                static_cast<float>(seedHash) * (1.0f / 65535.0f)};
            lcb.boltParams = {
                ctx.weatherSnap.lightningDistanceM,
                ctx.weatherSnap.lightningIsCloudToGround ? 1.0f : 0.0f,
                ctx.weatherSnap.fogExtinction,
                static_cast<float>(ctx.ng.weatherLightningCachedSegCount)};

            ctx.cmdList->SetGraphicsRootSignature(ctx.ng.weatherLightningRootSig);
            ctx.cmdList->SetPipelineState(lightningPso);
            ctx.cmdList->SetGraphicsRoot32BitConstants(
                0u, static_cast<UINT>(sizeof(WeatherLightningRootCbCpu) / 4u), &lcb, 0u);
            ctx.cmdList->SetGraphicsRootDescriptorTable(1u, depthSrvGpu);
            ctx.cmdList->SetGraphicsRootShaderResourceView(
                2u, ctx.ng.weatherLightningSegUpload[slotIdx]->GetGPUVirtualAddress());
            ctx.cmdList->DrawInstanced(6u, ctx.ng.weatherLightningCachedSegCount, 0u, 0u);
            ++ctx.perf.drawInstancedCount;
            ++ctx.perf.psoSwitchCount;
        }

        if (canDrawPrecip)
        {
            const float rainIntensity = std::clamp(ctx.weatherSnap.rainIntensity, 0.0f, 1.0f);
            const float snowIntensity = std::clamp(ctx.weatherSnap.snowIntensity, 0.0f, 1.0f);
            const float skyLinR = wpSrgbToLinear(ctx.eepHorizonHaze[0] * 0.5f);
            const float skyLinG = wpSrgbToLinear(ctx.eepHorizonHaze[1] * 0.5f);
            const float skyLinB = wpSrgbToLinear(ctx.eepHorizonHaze[2] * 0.5f);
            const float sunLinR = wpSrgbToLinear(ctx.eepSunColor[0]);
            const float sunLinG = wpSrgbToLinear(ctx.eepSunColor[1]);
            const float sunLinB = wpSrgbToLinear(ctx.eepSunColor[2]);
            const float tintR = std::clamp(skyLinR * 0.95f + sunLinR * 0.45f + 0.015f, 0.015f, 2.2f);
            const float tintG = std::clamp(skyLinG * 1.00f + sunLinG * 0.45f + 0.018f, 0.018f, 2.2f);
            const float tintB = std::clamp(skyLinB * 1.10f + sunLinB * 0.48f + 0.024f, 0.024f, 2.4f);

            const float camVx = std::clamp(ctx.camDeltaPerFrame[0] * 60.0f, -8.0f, 8.0f);
            const float camVy = std::clamp(ctx.camDeltaPerFrame[1] * 60.0f, -8.0f, 8.0f);
            const float camVz = std::clamp(ctx.camDeltaPerFrame[2] * 60.0f, -8.0f, 8.0f);

            const U32 flags =
                (useShelter ? 1u : 0u) |
                (ctx.weatherSnap.coastalFrontActive ? 2u : 0u);

            WeatherPrecipRootCbCpu cb{};
            cb.viewProj = ctx.viewProj;
            cb.camOriginAndTime = {
                ctx.camOrigin[0], ctx.camOrigin[1], ctx.camOrigin[2],
                ctx.weatherSnap.weatherTimeSec};
            // Match WeatherDirector aerodynamic drag curve so streak tilt aligns 100% with integrated advection.
            const float rawWx = std::clamp(ctx.weatherSnap.windXY[0], -32.0f, 32.0f);
            const float rawWy = std::clamp(ctx.weatherSnap.windXY[1], -32.0f, 32.0f);
            const float rawWMag = std::sqrt(rawWx * rawWx + rawWy * rawWy);
            const float pScale = (rawWMag > 1e-4f) ? (0.26f / (1.0f + rawWMag * 0.055f)) : 0.0f;
            cb.windAndFall = {
                rawWx * pScale,
                rawWy * pScale,
                3.8f + rainIntensity * 2.4f,
                rainIntensity};
            cb.rainTintAndSize = {
                tintR, tintG, tintB,
                std::clamp(ctx.weatherSnap.rainDropSize, 0.4f, 1.8f)};
            cb.camVelAndShutter = {camVx, camVy, camVz, 0.036f};
            cb.boxSizeAndNearFade = {24.0f, 24.0f, 20.0f, 0.65f};
            cb.snowParams = {
                snowIntensity,
                std::clamp(ctx.weatherSnap.snowSwirl, 0.0f, 1.0f),
                0.55f + snowIntensity * 0.55f,
                static_cast<float>(rainCount)};
            cb.shelterParams = {
                ctx.ng.weatherShelterAnchorWorld[0],
                ctx.ng.weatherShelterAnchorWorld[1],
                ctx.ng.weatherShelterAnchorWorld[2] + kShelterTopOffsetM,
                useShelter ? kShelterRangeZM : 0.0f};
            cb.frontOriginAndDir = {
                ctx.weatherSnap.coastalFrontOriginXY[0],
                ctx.weatherSnap.coastalFrontOriginXY[1],
                ctx.weatherSnap.coastalFrontDirXY[0],
                ctx.weatherSnap.coastalFrontDirXY[1]};
            cb.frontStateAndFlags = {
                ctx.weatherSnap.coastalFrontPosAlongDir,
                std::clamp(ctx.weatherSnap.coastalFrontHalfWidth, 4.0f, 1000.0f),
                static_cast<float>(flags),
                static_cast<float>(totalCount)};
            cb.viewportInvAndRevZ = {
                1.0f / static_cast<float>(ctx.targetWidth),
                1.0f / static_cast<float>(ctx.targetHeight),
                ctx.reverseZ ? 1.0f : 0.0f,
                0.0f};
            cb.precipDrift = {
                ctx.weatherSnap.precipWindDriftXY[0],
                ctx.weatherSnap.precipWindDriftXY[1],
                ctx.weatherSnap.precipRainFallOffsetM,
                ctx.weatherSnap.precipSnowFallOffsetM};

            ctx.cmdList->SetGraphicsRootSignature(ctx.ng.weatherPrecipRootSig);
            ctx.cmdList->SetPipelineState(precipPso);
            ctx.cmdList->SetGraphicsRoot32BitConstants(
                0u, static_cast<UINT>(sizeof(WeatherPrecipRootCbCpu) / 4u), &cb, 0u);
            ctx.cmdList->SetGraphicsRootDescriptorTable(1u, srvGpuBase);
            ctx.cmdList->DrawInstanced(6u, totalCount, 0u, 0u);
            ++ctx.perf.drawInstancedCount;
            ++ctx.perf.psoSwitchCount;
        }

        D3D12_RESOURCE_BARRIER depthToWrite = {};
        depthToWrite.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        depthToWrite.Transition.pResource = ctx.sceneDepthRes;
        depthToWrite.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        depthToWrite.Transition.StateBefore = kPrecipDepthSrv;
        depthToWrite.Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
        ctx.cmdList->ResourceBarrier(1u, &depthToWrite);
        ++ctx.perf.resourceBarrierCalls;
        ++ctx.perf.resourceTransitionsCount;
        return true;
    }

    namespace
    {
        constexpr U32 kWaterFoamDim  = 512u;
        constexpr U32 kWaterFoamMips = 10u; // 512..1

        // Deterministic seamless 512x512 4-channel RGBA8 lacy sea-foam fallback if weather_water_foam.png is missing:
        // R = dense whitecap core, G = lacy cellular webbing, B = fine micro-bubble erosion, A = foam micro-height.
        void buildFallbackWaterFoam512Rgba8(std::vector<std::uint8_t>& outPixels) noexcept
        {
            outPixels.assign(static_cast<std::size_t>(kWaterFoamDim) * kWaterFoamDim * 4u, 0u);
            auto hash2 = [](S32 x, S32 y, S32 period, U32 seed) noexcept -> float {
                S32 px = x % period; if (px < 0) px += period;
                S32 py = y % period; if (py < 0) py += period;
                U32 h = static_cast<U32>(px) * 374761393u + static_cast<U32>(py) * 668265263u + seed * 1442695041u;
                h = (h ^ (h >> 13u)) * 1274126177u;
                return static_cast<float>((h ^ (h >> 16u)) & 0xFFFFu) * (1.0f / 65535.0f);
            };
            auto worleySmin = [&hash2](float u, float v, S32 cells, U32 seed) noexcept -> float {
                const float gx = u * static_cast<float>(cells);
                const float gy = v * static_cast<float>(cells);
                const S32 cx = static_cast<S32>(std::floor(gx));
                const S32 cy = static_cast<S32>(std::floor(gy));
                constexpr float kSmooth = 8.5f;
                float expAcc = 0.0f;
                for (S32 dy = -1; dy <= 1; ++dy)
                {
                    for (S32 dx = -1; dx <= 1; ++dx)
                    {
                        const S32 nx = cx + dx;
                        const S32 ny = cy + dy;
                        const float px = static_cast<float>(nx) + 0.14f + 0.72f * hash2(nx, ny, cells, seed);
                        const float py = static_cast<float>(ny) + 0.14f + 0.72f * hash2(nx, ny, cells, seed + 17u);
                        const float rad = 0.34f + 0.28f * hash2(nx, ny, cells, seed + 53u);
                        const float ddx = gx - px;
                        const float ddy = gy - py;
                        const float dNorm = std::min(std::sqrt(ddx * ddx + ddy * ddy) / rad, 3.0f);
                        expAcc += std::exp(-kSmooth * dNorm);
                    }
                }
                return -std::log(std::max(expAcc, 1e-8f)) / kSmooth;
            };
            auto ss = [](float e0, float e1, float x) noexcept -> float {
                const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
                return t * t * (3.0f - 2.0f * t);
            };
            for (U32 y = 0u; y < kWaterFoamDim; ++y)
            {
                const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(kWaterFoamDim);
                for (U32 x = 0u; x < kWaterFoamDim; ++x)
                {
                    const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(kWaterFoamDim);
                    const float h0 = ss(0.58f, 1.04f, worleySmin(u, v, 6, 101u));
                    const float h1 = ss(0.55f, 1.00f, worleySmin(u, v, 14, 202u));
                    const float h2 = ss(0.50f, 0.96f, worleySmin(u, v, 28, 303u));
                    const float laceG = std::clamp(h0 * (0.30f + 0.70f * h1) * (0.45f + 0.55f * h2), 0.0f, 1.0f);
                    const float coreR = std::clamp(std::max(h0 * 0.75f + h1 * 0.35f, laceG * 0.85f), 0.0f, 1.0f);
                    const float microB = std::clamp(h1 * 0.45f + h2 * 0.55f, 0.0f, 1.0f);
                    const float heightA = std::clamp(coreR * 0.55f + laceG * 0.45f, 0.0f, 1.0f);
                    const std::size_t off = (static_cast<std::size_t>(y) * kWaterFoamDim + x) * 4u;
                    outPixels[off + 0u] = static_cast<std::uint8_t>(std::clamp(coreR * 255.0f + 0.5f, 0.0f, 255.0f));
                    outPixels[off + 1u] = static_cast<std::uint8_t>(std::clamp(laceG * 255.0f + 0.5f, 0.0f, 255.0f));
                    outPixels[off + 2u] = static_cast<std::uint8_t>(std::clamp(microB * 255.0f + 0.5f, 0.0f, 255.0f));
                    outPixels[off + 3u] = static_cast<std::uint8_t>(std::clamp(heightA * 255.0f + 0.5f, 0.0f, 255.0f));
                }
            }
        }

        // Load LGPL 512x512 4-channel RGBA8 tileable sea-foam PNG (user settings override -> skins/default/textures -> fallback).
        bool loadWaterFoamPngTo512Rgba8(std::vector<std::uint8_t>& outPixels) noexcept
        {
            if (!gDirUtilp)
            {
                return false;
            }
            const std::string candidates[2] = {
                gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "weather_water_foam.png"),
                gDirUtilp->getExpandedFilename(LL_PATH_SKINS, "default/textures", "weather_water_foam.png")
            };
            for (const std::string& path : candidates)
            {
                if (path.empty()) continue;
                try
                {
                    LLPointer<LLImagePNG> pngImg = new LLImagePNG;
                    LLPointer<LLImageRaw> rawImg = new LLImageRaw;
                    if (!pngImg->load(path) || !pngImg->decode(rawImg, 0.0f))
                    {
                        continue;
                    }
                    const U8* src = rawImg->getData();
                    const S32 w = rawImg->getWidth();
                    const S32 h = rawImg->getHeight();
                    const S32 c = rawImg->getComponents();
                    if (!src || w <= 0 || h <= 0 || c <= 0)
                    {
                        continue;
                    }
                    auto sampleRgba = [src, w, h, c](S32 sx, S32 sy) noexcept -> std::array<float, 4> {
                        const S32 cx = std::clamp(sx, 0, w - 1);
                        // LLImageRaw stores PNG rows bottom-up; flip to top-down D3D12 UV.
                        const S32 cy = std::clamp((h - 1) - sy, 0, h - 1);
                        const U8* p = src + (static_cast<std::size_t>(cy) * static_cast<std::size_t>(w) + static_cast<std::size_t>(cx)) * static_cast<std::size_t>(c);
                        if (c >= 4)
                        {
                            return {
                                static_cast<float>(p[0]) * (1.0f / 255.0f),
                                static_cast<float>(p[1]) * (1.0f / 255.0f),
                                static_cast<float>(p[2]) * (1.0f / 255.0f),
                                static_cast<float>(p[3]) * (1.0f / 255.0f)};
                        }
                        if (c == 3)
                        {
                            const float r = static_cast<float>(p[0]) * (1.0f / 255.0f);
                            const float g = static_cast<float>(p[1]) * (1.0f / 255.0f);
                            const float b = static_cast<float>(p[2]) * (1.0f / 255.0f);
                            return {r, g, b, std::clamp(r * 0.55f + g * 0.45f, 0.0f, 1.0f)};
                        }
                        const float l = static_cast<float>(p[0]) * (1.0f / 255.0f);
                        const float lace = std::clamp((l - 0.18f) * 1.35f, 0.0f, 1.0f);
                        return {l, lace, l, l};
                    };
                    outPixels.assign(static_cast<std::size_t>(kWaterFoamDim) * kWaterFoamDim * 4u, 0u);
                    if (w == static_cast<S32>(kWaterFoamDim) && h == static_cast<S32>(kWaterFoamDim))
                    {
                        for (U32 y = 0u; y < kWaterFoamDim; ++y)
                        {
                            for (U32 x = 0u; x < kWaterFoamDim; ++x)
                            {
                                const auto v = sampleRgba(static_cast<S32>(x), static_cast<S32>(y));
                                const std::size_t off = (static_cast<std::size_t>(y) * kWaterFoamDim + x) * 4u;
                                for (U32 ch = 0u; ch < 4u; ++ch)
                                {
                                    outPixels[off + ch] = static_cast<std::uint8_t>(std::clamp(v[ch] * 255.0f + 0.5f, 0.0f, 255.0f));
                                }
                            }
                        }
                    }
                    else
                    {
                        for (U32 y = 0u; y < kWaterFoamDim; ++y)
                        {
                            const float fy = ((static_cast<float>(y) + 0.5f) / static_cast<float>(kWaterFoamDim)) * static_cast<float>(h) - 0.5f;
                            const S32 y0 = static_cast<S32>(std::floor(fy));
                            const float wy = fy - static_cast<float>(y0);
                            for (U32 x = 0u; x < kWaterFoamDim; ++x)
                            {
                                const float fx = ((static_cast<float>(x) + 0.5f) / static_cast<float>(kWaterFoamDim)) * static_cast<float>(w) - 0.5f;
                                const S32 x0 = static_cast<S32>(std::floor(fx));
                                const float wx = fx - static_cast<float>(x0);
                                const auto v00 = sampleRgba(x0, y0);
                                const auto v10 = sampleRgba(x0 + 1, y0);
                                const auto v01 = sampleRgba(x0, y0 + 1);
                                const auto v11 = sampleRgba(x0 + 1, y0 + 1);
                                const std::size_t off = (static_cast<std::size_t>(y) * kWaterFoamDim + x) * 4u;
                                for (U32 ch = 0u; ch < 4u; ++ch)
                                {
                                    const float val = (v00[ch] * (1.0f - wx) + v10[ch] * wx) * (1.0f - wy) +
                                                      (v01[ch] * (1.0f - wx) + v11[ch] * wx) * wy;
                                    outPixels[off + ch] = static_cast<std::uint8_t>(std::clamp(val * 255.0f + 0.5f, 0.0f, 255.0f));
                                }
                            }
                        }
                    }
                    return true;
                }
                catch (...)
                {
                }
            }
            return false;
        }
    } // anonymous namespace

    bool ensureAndSyncDirectNativeWaterFoamLocked(
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng,
        D3D12FramePerfStats& perf,
        ID3D12GraphicsCommandList* cmdList,
        U32 frameSlot) noexcept
    {
        if (ng.weatherWaterFoamUploaded &&
            ng.weatherWaterFoamD3D12 != nullptr &&
            ng.lastBoundWaterFoam == ng.weatherWaterFoamD3D12 &&
            ng.lastBoundWaterFoamHeap == st.directPresentSrvMasterHeap)
        {
            return true;
        }
        ID3D12Device* dev = st.directPresentDevice;
        if (!dev || !cmdList || !st.directPresentSrvMasterHeap || !st.directPresentSrvHeap ||
            st.directPresentSrvDescriptorSize == 0u)
        {
            return false;
        }

        if (!ng.weatherWaterFoamUploaded)
        {
            D3D12_RESOURCE_DESC texDesc = {};
            texDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            texDesc.Width = kWaterFoamDim;
            texDesc.Height = kWaterFoamDim;
            texDesc.DepthOrArraySize = 1u;
            texDesc.MipLevels = static_cast<UINT16>(kWaterFoamMips);
            texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            texDesc.SampleDesc.Count = 1u;
            texDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
            texDesc.Flags = D3D12_RESOURCE_FLAG_NONE;

            if (!ng.weatherWaterFoamD3D12)
            {
                D3D12_HEAP_PROPERTIES defHeap = {};
                defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
                defHeap.CreationNodeMask = 1u;
                defHeap.VisibleNodeMask = 1u;
                if (FAILED(dev->CreateCommittedResource(
                        &defHeap, D3D12_HEAP_FLAG_NONE, &texDesc,
                        D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                        IID_PPV_ARGS(&ng.weatherWaterFoamD3D12))) ||
                    !ng.weatherWaterFoamD3D12)
                {
                    return false;
                }
                (void)ng.weatherWaterFoamD3D12->SetName(L"Firedodo_WaterFoam512_RGBA8");
            }

            D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprints[kWaterFoamMips] = {};
            UINT numRows[kWaterFoamMips] = {};
            UINT64 rowSizes[kWaterFoamMips] = {};
            UINT64 totalUploadBytes = 0u;
            dev->GetCopyableFootprints(
                &texDesc, 0u, kWaterFoamMips, 0u, footprints, numRows, rowSizes, &totalUploadBytes);
            if (totalUploadBytes == 0u)
            {
                return false;
            }

            if (!ng.weatherWaterFoamUpload)
            {
                D3D12_HEAP_PROPERTIES upHeap = {};
                upHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
                upHeap.CreationNodeMask = 1u;
                upHeap.VisibleNodeMask = 1u;
                D3D12_RESOURCE_DESC upDesc = {};
                upDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                upDesc.Width = totalUploadBytes;
                upDesc.Height = 1u;
                upDesc.DepthOrArraySize = 1u;
                upDesc.MipLevels = 1u;
                upDesc.Format = DXGI_FORMAT_UNKNOWN;
                upDesc.SampleDesc.Count = 1u;
                upDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                if (FAILED(dev->CreateCommittedResource(
                        &upHeap, D3D12_HEAP_FLAG_NONE, &upDesc,
                        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                        IID_PPV_ARGS(&ng.weatherWaterFoamUpload))) ||
                    !ng.weatherWaterFoamUpload)
                {
                    return false;
                }
                (void)ng.weatherWaterFoamUpload->SetName(L"Firedodo_WaterFoam512Upload");
            }

            std::vector<std::uint8_t> mipBuf;
            if (!loadWaterFoamPngTo512Rgba8(mipBuf))
            {
                buildFallbackWaterFoam512Rgba8(mipBuf);
            }

            void* mapped = nullptr;
            const D3D12_RANGE readNone{0u, 0u};
            if (FAILED(ng.weatherWaterFoamUpload->Map(0u, &readNone, &mapped)) || !mapped)
            {
                return false;
            }
            auto* dstBase = static_cast<std::uint8_t*>(mapped);
            std::memset(dstBase, 0, static_cast<std::size_t>(totalUploadBytes));

            std::vector<std::uint8_t> curMip = std::move(mipBuf);
            std::vector<std::uint8_t> nextMip;
            U32 curDim = kWaterFoamDim;
            for (U32 m = 0u; m < kWaterFoamMips; ++m)
            {
                const auto& fp = footprints[m];
                const std::size_t rowBytes = static_cast<std::size_t>(curDim) * 4u;
                for (U32 y = 0u; y < curDim; ++y)
                {
                    std::memcpy(
                        dstBase + fp.Offset + static_cast<std::size_t>(y) * fp.Footprint.RowPitch,
                        curMip.data() + static_cast<std::size_t>(y) * rowBytes,
                        rowBytes);
                }
                if (m + 1u < kWaterFoamMips)
                {
                    const U32 nextDim = std::max<U32>(1u, curDim >> 1u);
                    nextMip.resize(static_cast<std::size_t>(nextDim) * nextDim * 4u);
                    for (U32 ny = 0u; ny < nextDim; ++ny)
                    {
                        const U32 sy0 = std::min<U32>(ny * 2u, curDim - 1u);
                        const U32 sy1 = std::min<U32>(sy0 + 1u, curDim - 1u);
                        for (U32 nx = 0u; nx < nextDim; ++nx)
                        {
                            const U32 sx0 = std::min<U32>(nx * 2u, curDim - 1u);
                            const U32 sx1 = std::min<U32>(sx0 + 1u, curDim - 1u);
                            const std::size_t p00 = (static_cast<std::size_t>(sy0) * curDim + sx0) * 4u;
                            const std::size_t p10 = (static_cast<std::size_t>(sy0) * curDim + sx1) * 4u;
                            const std::size_t p01 = (static_cast<std::size_t>(sy1) * curDim + sx0) * 4u;
                            const std::size_t p11 = (static_cast<std::size_t>(sy1) * curDim + sx1) * 4u;
                            const std::size_t dstOff = (static_cast<std::size_t>(ny) * nextDim + nx) * 4u;
                            for (U32 ch = 0u; ch < 4u; ++ch)
                            {
                                const U32 sum =
                                    static_cast<U32>(curMip[p00 + ch]) +
                                    static_cast<U32>(curMip[p10 + ch]) +
                                    static_cast<U32>(curMip[p01 + ch]) +
                                    static_cast<U32>(curMip[p11 + ch]);
                                nextMip[dstOff + ch] = static_cast<std::uint8_t>((sum + 2u) >> 2u);
                            }
                        }
                    }
                    curMip.swap(nextMip);
                    curDim = nextDim;
                }
            }
            ng.weatherWaterFoamUpload->Unmap(0u, nullptr);

            for (U32 m = 0u; m < kWaterFoamMips; ++m)
            {
                D3D12_TEXTURE_COPY_LOCATION dstLoc = {};
                dstLoc.pResource = ng.weatherWaterFoamD3D12;
                dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                dstLoc.SubresourceIndex = m;

                D3D12_TEXTURE_COPY_LOCATION srcLoc = {};
                srcLoc.pResource = ng.weatherWaterFoamUpload;
                srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                srcLoc.PlacedFootprint = footprints[m];

                cmdList->CopyTextureRegion(&dstLoc, 0u, 0u, 0u, &srcLoc, nullptr);
            }

            D3D12_RESOURCE_BARRIER toSrv = {};
            toSrv.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            toSrv.Transition.pResource = ng.weatherWaterFoamD3D12;
            toSrv.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            toSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
            toSrv.Transition.StateAfter =
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            cmdList->ResourceBarrier(1u, &toSrv);
            ++perf.resourceBarrierCalls;
            ++perf.resourceTransitionsCount;
            ng.weatherWaterFoamUploaded = true;
        }

        if (ng.weatherWaterFoamUploaded &&
            ng.weatherWaterFoamD3D12 != nullptr &&
            (ng.lastBoundWaterFoam != ng.weatherWaterFoamD3D12 ||
             ng.lastBoundWaterFoamHeap != st.directPresentSrvMasterHeap))
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
            srvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srvDesc.Texture2D.MostDetailedMip = 0u;
            srvDesc.Texture2D.MipLevels = kWaterFoamMips;

            D3D12_CPU_DESCRIPTOR_HANDLE masterCpu =
                st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
            masterCpu.ptr += static_cast<SIZE_T>(kDirectNativeWaterFoamSrvSlot) *
                             st.directPresentSrvDescriptorSize;
            dev->CreateShaderResourceView(ng.weatherWaterFoamD3D12, &srvDesc, masterCpu);
            firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWaterFoamSrvSlot);

            const D3D12_CPU_DESCRIPTOR_HANDLE curSlotCpu = unifiedSvCpuHandle(
                st.directPresentSrvHeap, st.directPresentSrvDescriptorSize,
                frameSlot % kDirectNativeSrvFrameRegionCount, 0u, kDirectNativeWaterFoamSrvSlot);
            dev->CopyDescriptorsSimple(
                1u, curSlotCpu, masterCpu, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

            ng.lastBoundWaterFoam = ng.weatherWaterFoamD3D12;
            ng.lastBoundWaterFoamHeap = st.directPresentSrvMasterHeap;
        }
        return ng.weatherWaterFoamUploaded;
    }
} // namespace firedodo_d3d12_cutover
