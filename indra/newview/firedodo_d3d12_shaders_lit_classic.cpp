// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_shaders_lit_classic.cpp
 * @brief Classic native D3D12 3D lit and sky HLSL sources (split from firedodo_d3d12_shaders.cpp in M6a)
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_weather_hlsl_shared_internal.h"
#include "firedodo_d3d12_skin_look_hlsl_internal.h"

#include <string>

namespace firedodo_d3d12_cutover
{
    const char* firedodoGetNativeCutover3DAndSkyHlsl() noexcept
    {
        static const std::string kNativeCutover3DAndSkyHlsl = std::string(R"(
// Exact stock srgbF.glsl transfer functions:
// - srgb_to_linear MUST NOT clamp inputs > 1.0 (classic_mode sums up to 2.1 in sRGB domain before expanding).
// - linear_to_srgb MUST clamp inputs to [0.0, 1.0].
float firedodoSrgbToLinearChannel(float v)
{
    return v <= 0.04045f ? (v / 12.92f) : pow(max(0.0f, (v + 0.055f) / 1.055f), 2.4f);
}
float3 firedodoSrgbToLinearRgb(float3 v)
{
    return float3(
        firedodoSrgbToLinearChannel(v.r),
        firedodoSrgbToLinearChannel(v.g),
        firedodoSrgbToLinearChannel(v.b));
}
float firedodoLinearToSrgbChannel(float v)
{
    float c = saturate(v);
    return c < 0.0031308f ? (c * 12.92f) : (1.055f * pow(c, 1.0f / 2.4f) - 0.055f);
}
float3 firedodoLinearToSrgbRgb(float3 v)
{
    return float3(
        firedodoLinearToSrgbChannel(v.r),
        firedodoLinearToSrgbChannel(v.g),
        firedodoLinearToSrgbChannel(v.b));
}
float3 firedodoSanitizeHdrRgb(float3 value)
{
    value = float3(
        isinf(value.x) ? 16.0f : value.x,
        isinf(value.y) ? 16.0f : value.y,
        isinf(value.z) ? 16.0f : value.z);
    value = float3(
        isnan(value.x) ? 0.0f : value.x,
        isnan(value.y) ? 0.0f : value.y,
        isnan(value.z) ? 0.0f : value.z);
    return clamp(value, 0.0f, 65000.0f);
}
#if defined(FIREDODO_PBR_SDR_COLOR) || defined(FIREDODO_SDR_WORLD_RTV)
float3 firedodoSdrDecodeRgb(float3 v)
{
    return firedodoSrgbToLinearRgb(v);
}
#endif
float computeSpecularAO(float NdotV, float ao, float roughness, uint waveFlags, float materialAo = 1.0f)
{
    if ((waveFlags & (1u << 14u)) != 0u) // kWaveCFlagDisableSpecularOcclusion
        return materialAo;
    return (ao < 0.9999f)
        ? saturate(pow(max(NdotV + ao, 1e-4f), exp2(-16.0f * roughness - 1.0f)) - 1.0f + ao)
        : 1.0f;
}

#ifdef FIREDODO_SM66_BINDLESS
cbuffer BindlessPushCB : register(b0, space0)
{
    uint uDrawPacketIndex;
    uint uSrvHeapFrameBase;
    uint uPassModeAndFlags;
    uint uPassAux;
};

static uint gFiredodoActiveDrawPacketIndex;
// What a pane of glass does to the picture behind it (firedodoApplyGlassScreenSpaceRefraction), read by the dual-source alpha entry.
static float3 gFiredodoGlassLetsThrough = float3(1.0f, 1.0f, 1.0f);
static float3 gFiredodoGlassFromBeside = float3(0.0f, 0.0f, 0.0f);

cbuffer NativeD3D12FrameConstants : register(b1, space0)
{
    row_major float4x4 uShadowViewProj;
    float4 uCsmSplits;
    float4 uShadowParams;
    float4 uAvatarSkinJoints[4];
    float4 uLocalProbeCountAndParams;
    float4 uLocalProbePosAndRadius[8];
    float4 uLocalProbeExtentsAndAmbiance[8];
    float4 uEepSunColorAndIntensity;
    float4 uEepAmbientColorAndProbeAmb;
    float4 uEepSkyZenithAndMoon;
    float4 uEepSkyHorizonAndHaze;
    float4 uEepCloudColorAndDensity;
    float4 uEepWaterFogColorAndDensity;
    float4 uReflectionProbePosRadius;
    float4 uReflectionProbeParams;
    float4 uPbrSelectedLightAndClassicMode;
    float4 uPbrAmbientAndCloudShadow;
    float4 uPbrBlueDensityAndHazeDensity;
    float4 uPbrScalesAndDensity;
    float4 uPbrSelectedWorldLightAndLightnormY;
    row_major float4x4 uCsmViewProj[4];
    row_major float4x4 uMainViewProj;
    row_major float4x4 uMainInvViewProj;
    row_major float4x4 uPlanarMirrorViewProj;
    float4 uPlanarMirrorPlaneAndActive;
    float4 uPlanarMirrorParams;
    uint4  uPunctualAndWaveBCounts;
    uint4  uEepSkyTexSlots;
    float4 uEepCloudScrollAndScale;
    float4 uEepMoonDirAndPhase;
    float4 uEepStarAndCelestialParams;
    float4 uEepSunBasisUpAndScale;
    float4 uEepMoonBasisUpAndScale;
    float4 uMultiProbeMipAndFlags[4];
    float4 uGtaoAndDebugAlphaParams;
    float4 uEepRawBlueHorizonAndHazeHorizon;
    float4 uEepRawBlueDensityAndHazeDensity;
    float4 uEepRawSunlightAndDensityMult;
    float4 uEepRawMoonlightAndDistMult;
    float4 uEepRawAmbientAndMaxY;
    float4 uEepGlowAndSunMoonFactor;
    float4 uEepCloudPosDensity1;
    float4 uEepCloudPosDensity2;
    float4 uEepRawCloudColorAndStarGated;
    float4 uEepWaterFogColorAndDensityRaw;
    float4 uEepUnderwaterFogParams;
    uint4  uEepCelestialAndWaterFlags;
    float4 uWaterCausticsAndShadowDetailParams;
    float4 uClusteredAndSpecularAaParams;
    float4 uRtxShadowParams;
    float4 uWaveDVisualParams;
    uint4  uMipFeedbackParams;
    float4 uLocalProbeInvQuat[8];
    float4 uEepWaterWaveDirs;
    float4 uEepWaterNormalAndFresnel;
    float4 uEepWaterRefractAndBlur;
    float4 uWeatherWaterAndWaveParams;
    float4 uWeatherWindAndFrontParams;
    float4 uWeatherSurfaceParams;
    float4 uWeatherShelterBounds;
    float4 uWeatherFrontGeo;
    float4 uWeatherFrontTiming;
    float4 uWeatherCloudMapParams;
    float4 uWeatherVolCloudAndLightningParams;
    float4 uWaterDenseGridParams;
    float4 uWaterTerrainHeightParams;
    float4 uDxrPhase2Params;
    float4 uWaterSeaShape;
    float4 uWaterSeaLook;
    float4 uWaterGlintAndFftParams;
    float4 uWaterFoamMiddle;
    float4 uWeatherSnowTrailParams;
    float4 uWeatherFlowRainParams;
    float4 uWaterRegionWaveUvOffset;
    float4 uWeatherTempParams;
    float4 uWeatherThermalExtraParams;
    float4 uWeatherRegionOriginXY;
    float4 uSkinLookParams;
    float4 uAirLightRow[3]; // clip x, y and w in the view of the grid of air light
    float4 uAirLightParams; // x=ambient light that is enough for the room light (0: no grid), y=slot of the grid, z=smallest share of the sky light, w=room light
    float4 uWaterSeaDirAndFoamShift; // xy=where the waves go, zw=place in the floating foam = place in the resting water - this
    float4 uWaterStreakAxisAndShift; // xy=across the white streaks (patterns per m), zw=place in their pattern - this
    float4 uWaterHiddenSlope[2]; // slope variance of the waves that disappear in a pixel that covers 0.04, 0.12, 0.36 .. 87.5 m
    float4 uWaterFarLand; // the far map of the land: xy=corner, z=1/width (0: none). The near one is uWaterTerrainHeightParams
    float4 uWeatherDaylight; // the light under the clouds of the weather: rgb=on a white level surface (linear), w=how closed they are (0: the region's own light)
    float4 uWeatherDaylightShares; // x=share of it from the sky, y=share of the sun's disc that is seen, z=old skies: what is left of the sun where it is not sRGB, w=what the ground throws back
    float4 uSkinDetailParams;      // x=ear/finger backlit transmission strength, y=skin dual-normal strength, z=fur/fluff strength, w=eye cornea gloss strength
    float4 uWaterAvatarNoFoam[16]; // xy=region XY, z=radius (m), w=1 active (suppress shoreline contact foam around avatars)
};

cbuffer BindlessPassFrameCB : register(b2, space0)
{
    row_major float4x4 uUnjitteredViewProj;
    row_major float4x4 uPrevViewProjForCurrCamRel;
    row_major float4x4 uActiveShadowViewProj;
    float4 uFrameSunDirAndIntensity;
    float4 uFrameCameraOriginAndTime;
    float4 uViewportAndNearZ;
    uint4  uGlobalSrvSlots;
};

struct FiredodoGpuDrawPacket
{
    float4 worldRow0;
    float4 worldRow1;
    float4 worldRow2;
    float4 prevWorldRow0;
    float4 prevWorldRow1;
    float4 prevWorldRow2;
    float4 baseColorFactor;
    float4 materialParams;
    float4 texCoordScaleBias;
    float4 pbrEmissiveRgb;
    uint4  srvHeapIndices;
    uint4  metaPacked;
};

StructuredBuffer<FiredodoGpuDrawPacket> gDrawPackets    : register(t0, space1);
StructuredBuffer<uint4>                 gPrevSkinnedPos : register(t1, space1);

bool firedodoLitDecodeOctTangent15x2(uint packed, out float3 outT, out float outSign)
{
    outT = float3(0.0f, 0.0f, 0.0f);
    outSign = 0.0f;
    if ((packed & 0x80000000u) == 0u)
    {
        return false;
    }
    const int sx = int((packed & 0x7FFFu) << 17u) >> 17;
    const int sy = int(((packed >> 15u) & 0x7FFFu) << 17u) >> 17;
    float2 e = clamp(float2(float(sx), float(sy)) * (1.0f / 16383.0f), -1.0f, 1.0f);
    float3 t = float3(e.x, e.y, 1.0f - abs(e.x) - abs(e.y));
    if (t.z < 0.0f)
    {
        const float2 s = float2(t.x >= 0.0f ? 1.0f : -1.0f, t.y >= 0.0f ? 1.0f : -1.0f);
        t.xy = (1.0f - abs(t.yx)) * s;
    }
    const float lenSq = dot(t, t);
    if (lenSq <= 1e-12f || !isfinite(lenSq))
    {
        return false;
    }
    outT = t * rsqrt(lenSq);
    outSign = ((packed & 0x40000000u) != 0u) ? 1.0f : -1.0f;
    return true;
}

struct FiredodoGpuRegionWaterEntry
{
    float4 regionOriginAndSize;
    float4 waterLevelAndFlags;
};

struct FiredodoGpuDrawTexMatrix2x3
{
    float4 rowU;
    float4 rowV;
};

float2 firedodoApplyDrawTexMatrix2x3(FiredodoGpuDrawPacket pkt, float2 uv)
{
    if (((pkt.metaPacked.x & 4096u) != 0u) && ((uPunctualAndWaveBCounts.w & 4096u) != 0u))
    {
        const uint tmIdx =
            ((pkt.metaPacked.x >> 13u) & 7u) |
            (((pkt.metaPacked.x >> 19u) & 31u) << 3u) |
            (((pkt.metaPacked.x >> 27u) & 31u) << 8u);
        StructuredBuffer<FiredodoGpuDrawTexMatrix2x3> tmBuf = ResourceDescriptorHeap[uSrvHeapFrameBase + 8229u];
        const FiredodoGpuDrawTexMatrix2x3 tm = tmBuf[tmIdx];
        uv = float2(dot(uv, tm.rowU.xy) + tm.rowU.z, dot(uv, tm.rowV.xy) + tm.rowV.z);
    }
    return uv;
}

bool firedodoShouldCullBindlessShadowCaster(FiredodoGpuDrawPacket pkt)
{
    const uint casterFilter = (uPassModeAndFlags & (65536u | 131072u));
    if (casterFilter == 65536u || casterFilter == 131072u)
    {
        const uint arenaMode = (pkt.metaPacked.z >> 30u);
        const bool isDynamicArenaCaster = ((pkt.metaPacked.z & 536870912u) != 0u);
        const bool isStaticCaster = (arenaMode == 1u) && ((pkt.metaPacked.y & 128u) == 0u) && !isDynamicArenaCaster;
        return (casterFilter == 65536u) ? isStaticCaster : !isStaticCaster;
    }
    return false;
}

float3 firedodoWorldPosCamRel(FiredodoGpuDrawPacket pkt, float4 localPos4)
{
    precise float4 r0 = pkt.worldRow0;
    precise float4 r1 = pkt.worldRow1;
    precise float4 r2 = pkt.worldRow2;
    if ((uPassModeAndFlags & 524288u) != 0u)
    {
        r0.w -= uFrameCameraOriginAndTime.x;
        r1.w -= uFrameCameraOriginAndTime.y;
        r2.w -= uFrameCameraOriginAndTime.z;
    }
    return float3(dot(r0, localPos4), dot(r1, localPos4), dot(r2, localPos4));
}

struct RoleUvTransform { float3 rowU; float3 rowV; };
float2 applyRoleUv(RoleUvTransform transform, float2 uv)
{
    const float3 input = float3(uv, 1.0f);
    return float2(dot(transform.rowU, input), dot(transform.rowV, input));
}

bool isMainReverseZActive()
{
#ifdef FIREDODO_NATIVE_MAIN_REVERSE_Z
    return true;
#else
    return (uPassModeAndFlags & 256u) != 0u;
#endif
}

bool isBindlessCapturedIblActive()
{
#ifdef FIREDODO_PBR_CAPTURED_IBL
    return true;
#else
    return (uPassModeAndFlags & 1024u) != 0u;
#endif
}
)") + std::string(R"(
bool isBindlessPbrEmissiveRgbActive()
{
#ifdef FIREDODO_PBR_EMISSIVE_RGB
    return true;
#else
    return (uPassModeAndFlags & 2048u) != 0u;
#endif
}

void bindlessResolveFlagsAndCutoff(FiredodoGpuDrawPacket pkt, out uint outMatFlags, out float outAlphaCutoff)
{
    const uint passMode = (uPassModeAndFlags & 0xFFu);
    const uint lowMetaFlags = (pkt.metaPacked.y & 0x007FFFFFu);
    const uint rawFlags = (lowMetaFlags != 0u)
        ? lowMetaFlags
        : (((uint)(pkt.texCoordScaleBias.w + 0.5f)) & 0x007FFFFFu);
    if (passMode == 5u)
    {
        // Paket 9: Keep 2-pass rigged alpha Depth-Only Core strictly for genuinely opaque hair cores
        // (>= 0.97f, no mip relaxation) so semi-transparent sheer clothing folds never occlude back folds.
        outAlphaCutoff = 0.97f;
        outMatFlags = (rawFlags | 256u) & ~512u;
    }
    else if (passMode == 6u)
    {
        outAlphaCutoff = 0.004f;
        outMatFlags = (rawFlags | 256u | 512u);
    }
    else if (passMode == 2u)
    {
        const float shCut = f16tof32((pkt.metaPacked.w >> 16u) & 0x7FFFu);
        outAlphaCutoff = (shCut > 0.0f) ? shCut : pkt.texCoordScaleBias.z;
        outMatFlags = rawFlags;
    }
    else
    {
        outAlphaCutoff = pkt.texCoordScaleBias.z;
        outMatFlags = rawFlags;
    }
}

float firedodoBayer4x4Threshold(float2 svPosXy)
{
    const uint2 p = uint2(svPosXy) & 3u;
    const uint b0 = ((p.x ^ p.y) & 1u) << 3u;
    const uint b1 = (p.y & 1u) << 2u;
    const uint b2 = (((p.x ^ p.y) >> 1u) & 1u) << 1u;
    const uint b3 = (p.y >> 1u) & 1u;
    return (float(b0 | b1 | b2 | b3) + 0.5f) * (1.0f / 16.0f);
}

void firedodoApplyBayerDitherClip(float2 svPosXy, uint packedMetaY)
{
    const uint ditherCov255 = (packedMetaY >> 23u) & 0xFFu;
    if (ditherCov255 >= 1u && ditherCov255 <= 254u)
    {
        const float bayer = firedodoBayer4x4Threshold(svPosXy);
        const float cov = (float(ditherCov255) + 0.5f) * (1.0f / 255.0f);
        const bool invertDither = (packedMetaY & 0x80000000u) != 0u;
        if (invertDither ? (bayer < (1.0f - cov)) : (bayer >= cov))
        {
            discard;
        }
    }
}

uint firedodoSamplerBankBase()
{
    return (uPassAux & 0x30u);
}

float4 bindlessGetResolvedTexCoordScaleBias()
{
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    uint effFlags = 0u;
    float effCutoff = 0.0f;
    bindlessResolveFlagsAndCutoff(pkt, effFlags, effCutoff);
    return float4(pkt.texCoordScaleBias.xy, effCutoff, (float)effFlags);
}

#define uSunDirAndIntensity uFrameSunDirAndIntensity
#define uCameraOriginAndTime uFrameCameraOriginAndTime
#define uBaseColorFactor (gDrawPackets[gFiredodoActiveDrawPacketIndex].baseColorFactor)
#define uMaterialParams (gDrawPackets[gFiredodoActiveDrawPacketIndex].materialParams)
#define uTexCoordScaleBias (bindlessGetResolvedTexCoordScaleBias())
#define uPbrEmissiveRgb (gDrawPackets[gFiredodoActiveDrawPacketIndex].pbrEmissiveRgb)

float4 firedodoSampleAlbedoWrap(float2 uv)
{
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    Texture2D<float4> tex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(pkt.srvHeapIndices.x, 32767u))];
    SamplerState samp = SamplerDescriptorHeap[NonUniformResourceIndex(firedodoSamplerBankBase() + (pkt.metaPacked.x & 7u))];
    return tex.Sample(samp, uv);
}

float firedodoGetMipGradScale()
{
    return (uMipFeedbackParams.y != 0u) ? clamp(asfloat(uMipFeedbackParams.y), 0.125f, 1.0f) : 1.0f;
}

float4 firedodoSampleAlbedoGrad(float2 uv, float2 ddxUv, float2 ddyUv)
{
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    Texture2D<float4> tex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(pkt.srvHeapIndices.x, 32767u))];
    SamplerState samp = SamplerDescriptorHeap[NonUniformResourceIndex(firedodoSamplerBankBase() + (pkt.metaPacked.x & 7u))];
    const float gScale = firedodoGetMipGradScale();
    return tex.SampleGrad(samp, uv, ddxUv * gScale, ddyUv * gScale);
}

float4 firedodoSampleAlbedoBias(float2 uv, float mipBias)
{
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    Texture2D<float4> tex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(pkt.srvHeapIndices.x, 32767u))];
    SamplerState samp = SamplerDescriptorHeap[NonUniformResourceIndex(firedodoSamplerBankBase() + (pkt.metaPacked.x & 7u))];
    return tex.SampleBias(samp, uv, mipBias);
}

// Alpha of the whole texture on average: its smallest picture.
float firedodoMeanAlbedoAlpha()
{
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    Texture2D<float4> tex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(pkt.srvHeapIndices.x, 32767u))];
    SamplerState sClampUnbiased = SamplerDescriptorHeap[firedodoSamplerBankBase() + 8u];
    return tex.SampleLevel(sClampUnbiased, float2(0.5f, 0.5f), 15.0f).a;
}

float4 firedodoSampleAlbedoClamp(float2 uv)
{
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    Texture2D<float4> tex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(pkt.srvHeapIndices.x, 32767u))];
    SamplerState sClampUnbiased = SamplerDescriptorHeap[firedodoSamplerBankBase() + 8u];
    return tex.Sample(sClampUnbiased, uv);
}

float4 firedodoSampleNormalWrap(float2 uv, float2 ddxUv, float2 ddyUv)
{
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    Texture2D<float4> tex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(pkt.srvHeapIndices.y, 32767u))];
    SamplerState samp = SamplerDescriptorHeap[NonUniformResourceIndex(firedodoSamplerBankBase() + (pkt.metaPacked.x & 7u))];
    const float gScale = firedodoGetMipGradScale();
    return tex.SampleGrad(samp, uv, ddxUv * gScale, ddyUv * gScale);
}
)") + std::string(R"(
float4 firedodoSampleNormalLevel0(float2 uv)
{
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    Texture2D<float4> tex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(pkt.srvHeapIndices.y, 32767u))];
    SamplerState samp = SamplerDescriptorHeap[NonUniformResourceIndex(firedodoSamplerBankBase() + (pkt.metaPacked.x & 7u))];
    return tex.SampleLevel(samp, uv, 0.0f);
}

float2 firedodoGetNormalDimensions()
{
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    Texture2D<float4> tex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(pkt.srvHeapIndices.y, 32767u))];
    uint w = 0u, h = 0u;
    tex.GetDimensions(w, h);
    return float2((w > 0u) ? float(w) : 128.0f, (h > 0u) ? float(h) : 128.0f);
}

bool firedodoHasNonDefaultNormalMap()
{
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    return pkt.srvHeapIndices.y >= 6u;
}

float4 firedodoSampleOrmWrap(float2 uv, float2 ddxUv, float2 ddyUv)
{
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    Texture2D<float4> tex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(pkt.srvHeapIndices.z, 32767u))];
    SamplerState samp = SamplerDescriptorHeap[NonUniformResourceIndex(firedodoSamplerBankBase() + ((pkt.metaPacked.x >> 16u) & 7u))];
    const float gScale = firedodoGetMipGradScale();
    return tex.SampleGrad(samp, uv, ddxUv * gScale, ddyUv * gScale);
}

float4 firedodoSampleEmissiveWrap(float2 uv, float2 ddxUv, float2 ddyUv)
{
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    Texture2D<float4> tex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(pkt.srvHeapIndices.w, 32767u))];
    SamplerState samp = SamplerDescriptorHeap[NonUniformResourceIndex(firedodoSamplerBankBase() + ((pkt.metaPacked.x >> 24u) & 7u))];
    const float gScale = firedodoGetMipGradScale();
    return tex.SampleGrad(samp, uv, ddxUv * gScale, ddyUv * gScale);
}

float2 firedodoGetAlbedoDimensions()
{
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    Texture2D<float4> tex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(pkt.srvHeapIndices.x, 32767u))];
    uint w = 0u, h = 0u;
    tex.GetDimensions(w, h);
    return float2((w > 0u) ? float(w) : 512.0f, (h > 0u) ? float(h) : 512.0f);
}

uint firedodoSrvSlotToWorldTexPoolIdx(uint srvSlot)
{
    if (srvSlot >= 6u && srvSlot < 8192u)
    {
        return srvSlot - 6u;
    }
    if (srvSlot >= 8256u && srvSlot < 24646u)
    {
        return 8186u + (srvSlot - 8256u);
    }
    return 24576u;
}

void firedodoRecordMipFeedback(float2 svPosXy, float2 ddxUv, float2 ddyUv)
{
    const uint uMipFeedbackUavIdx = uMipFeedbackParams.x;
    if (uMipFeedbackUavIdx == 0xFFFFFFFFu || (uPassModeAndFlags & 262144u) != 0u)
    {
        return;
    }
    const uint2 px = uint2(svPosXy);
    const uint fbSampleIdx = (uint(uWaveDVisualParams.w) >> 2u) & 63u;
    if (((px.x & 7u) != (fbSampleIdx & 7u)) || ((px.y & 7u) != ((fbSampleIdx >> 3u) & 7u)))
    {
        return;
    }
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    const uint srvSlot = pkt.srvHeapIndices.x;
    const uint worldTexSlot = firedodoSrvSlotToWorldTexPoolIdx(srvSlot);
    if (worldTexSlot >= 24576u)
    {
        return;
    }
    Texture2D<float4> albedoTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(srvSlot, 32767u))];
    uint texW = 0u;
    uint texH = 0u;
    albedoTex.GetDimensions(texW, texH);
    if (texW == 0u || texH == 0u)
    {
        return;
    }
    const float gScale = firedodoGetMipGradScale();
    const float2 dimF = float2(float(texW), float(texH)) * gScale;
    const float2 dxTex = ddxUv * dimF;
    const float2 dyTex = ddyUv * dimF;
    const float dxSq = dot(dxTex, dxTex);
    const float dySq = dot(dyTex, dyTex);
    const float maxRhoSq = max(dxSq, dySq);
    const float minRhoSq = min(dxSq, dySq);
    const float anisoRhoSq = max(minRhoSq, maxRhoSq * (1.0f / 256.0f));
    const float lodF = 0.5f * log2(max(anisoRhoSq, 1e-8f));
    const uint lodUint = uint(clamp(floor(max(lodF, 0.0f)), 0.0f, 15.0f));
    RWByteAddressBuffer mipFeedbackBuf = ResourceDescriptorHeap[uMipFeedbackUavIdx];
    // Plain InterlockedMin (no Wave intrinsics): bundled dxcompiler.dll v1.9.2607.0
    // aborts with STATUS_BREAKPOINT on Wave intrinsics inside the large bindless lit PS.
    // The 8x8 frame-rotating sub-sampling above reduces atomics and GetDimensions by 64x (98.44%).
    mipFeedbackBuf.InterlockedMin(worldTexSlot * 4u, lodUint);
}

float firedodoLoadShadowTexel(int2 xy, int cascadeIdx)
{
    const uint shSlot = (uGlobalSrvSlots.x != 0u) ? min(uGlobalSrvSlots.x, 32767u) : 5u;
    Texture2DArray<float> shTex = ResourceDescriptorHeap[uSrvHeapFrameBase + shSlot];
    return shTex.Load(int4(xy.x, xy.y, cascadeIdx, 0));
}

float4 firedodoSampleReflProbeCubeLevel(float3 dir, float lod)
{
    const uint slot = (uGlobalSrvSlots.y != 0u) ? min(uGlobalSrvSlots.y, 32767u) : 8198u;
    TextureCube<float4> cubeTex = ResourceDescriptorHeap[uSrvHeapFrameBase + slot];
    SamplerState sClampUnbiased = SamplerDescriptorHeap[firedodoSamplerBankBase() + 8u];
    return cubeTex.SampleLevel(sClampUnbiased, dir, lod);
}

float4 firedodoSampleIrrProbeCubeLevel(float3 dir, float lod)
{
    const uint hiSlot = (uGlobalSrvSlots.w >> 16u);
    const uint slot = (hiSlot != 0u) ? min(hiSlot, 32767u) : 8205u;
    TextureCube<float4> cubeTex = ResourceDescriptorHeap[uSrvHeapFrameBase + slot];
    SamplerState sClampUnbiased = SamplerDescriptorHeap[firedodoSamplerBankBase() + 8u];
    return cubeTex.SampleLevel(sClampUnbiased, dir, lod);
}

float2 firedodoSampleBrdfLutLevel(float2 uv)
{
    const uint slot = (uGlobalSrvSlots.z != 0u) ? min(uGlobalSrvSlots.z, 32767u) : 8203u;
    Texture2D<float2> lutTex = ResourceDescriptorHeap[uSrvHeapFrameBase + slot];
    SamplerState sClampUnbiased = SamplerDescriptorHeap[firedodoSamplerBankBase() + 8u];
    return lutTex.SampleLevel(sClampUnbiased, uv, 0.0f).rg;
}

RoleUvTransform firedodoLoadRoleUvTransform(uint idx)
{
    const uint loSlot = (uGlobalSrvSlots.w & 0xFFFFu);
    const uint slot = (loSlot != 0u) ? min(loSlot, 32767u) : 8204u;
    StructuredBuffer<RoleUvTransform> roleBuf = ResourceDescriptorHeap[uSrvHeapFrameBase + slot];
    return roleBuf[idx];
}

float firedodoSampleScreenGtao(float2 svPosXy, float allowAlphaWeight = 0.0f)
{
    const bool isAlphaPass = ((uPassModeAndFlags & 0xFFu) >= 4u);
    if (((uPassModeAndFlags & 262144u) != 0u) || (isAlphaPass && allowAlphaWeight <= 1e-4f))
    {
        return 1.0f;
    }
    if ((uPunctualAndWaveBCounts.w & 64u) == 0u)
    {
        return 1.0f;
    }
    const float effect = saturate(uGtaoAndDebugAlphaParams.y);
    if (effect <= 1e-4f)
    {
        return 1.0f;
    }
    Texture2D<float4> gtaoTex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8226u];
    float2 invSize = uGtaoAndDebugAlphaParams.zw;
    if (invSize.x <= 1e-7f || invSize.y <= 1e-7f)
    {
        if (uViewportAndNearZ.x > 0.5f && uViewportAndNearZ.y > 0.5f)
        {
            invSize = rcp(uViewportAndNearZ.xy);
        }
        else
        {
            uint gw = 0u, gh = 0u;
            gtaoTex.GetDimensions(gw, gh);
            invSize = (gw > 0u && gh > 0u) ? rcp(float2(float(gw), float(gh))) : float2(1.0f / 1920.0f, 1.0f / 1080.0f);
        }
    }
    const float2 halfTexel = 0.5f * invSize;
    const float2 uv = clamp(svPosXy * invSize, halfTexel, 1.0f - halfTexel);
    SamplerState sClampUnbiased = SamplerDescriptorHeap[firedodoSamplerBankBase() + 8u];
    const float rawGtao = saturate(gtaoTex.SampleLevel(sClampUnbiased, uv, 0.0f).r);
    const float ao = lerp(1.0f, rawGtao, effect);
    return isAlphaPass ? lerp(1.0f, ao, saturate(allowAlphaWeight)) : ao;
}

float firedodoComputeCoplanarOpaqueOverlayWeight(
    float2 svPosXy,
    float3 fragWorldCamRel,
    out float outShadowOverlayW,
    out float outRiggedDecalW,
    float fragClipW = 0.0f,
    float fragCamDist = 0.0f)
{
    outShadowOverlayW = 0.0f;
    outRiggedDecalW = 0.0f;
#ifdef FIREDODO_OPAQUE_MASK_PASS_ONLY
    return 0.0f;
#else
    if (((uPassModeAndFlags & 262144u) != 0u) || ((uPassModeAndFlags & 0xFFu) < 4u))
    {
        return 0.0f;
    }
    if (((uEepCelestialAndWaterFlags.w & 16u) == 0u) && ((uPunctualAndWaveBCounts.w & 2048u) == 0u))
    {
        return 0.0f;
    }
    Texture2D<float> opaqueDepthTex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8227u];
    uint dw = 0u, dh = 0u;
    if (uViewportAndNearZ.x > 1.0f && uViewportAndNearZ.y > 1.0f)
    {
        dw = uint(uViewportAndNearZ.x + 0.5f);
        dh = uint(uViewportAndNearZ.y + 0.5f);
    }
    else
    {
        opaqueDepthTex.GetDimensions(dw, dh);
    }
    if (dw == 0u || dh == 0u)
    {
        return 0.0f;
    }
    const int2 px = clamp(int2(svPosXy), int2(0, 0), int2(int(dw) - 1, int(dh) - 1));
    const float rawD = opaqueDepthTex.Load(int3(px, 0));
    const bool revZ = isMainReverseZActive();
    if (revZ ? (rawD <= 1e-6f) : (rawD >= 0.999999f))
    {
        return 0.0f;
    }
    const float2 uv = (float2(px) + 0.5f) / float2(float(dw), float(dh));
    const float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    const float4 clipIn = float4(ndc, rawD, 1.0f);
    const float hw = dot(uMainInvViewProj[3], clipIn);
    if (!isfinite(hw) || abs(hw) <= 1e-7f)
    {
        return 0.0f;
    }
    const float invHw = rcp(hw);
    if (fragClipW > 1e-4f && fragCamDist > 0.0f)
    {
        // Both points share the same screen ray: reject non-coplanar fragments (> 25 cm depth gap)
        // using 1 matrix row before computing the remaining 3 rows of uMainInvViewProj + length().
        const float raySepEst = abs(invHw - fragClipW) * (fragCamDist * rcp(fragClipW));
        if (raySepEst > 0.25f)
        {
            return 0.0f;
        }
    }
    const float3 opaquePosCamRel = float3(
        dot(uMainInvViewProj[0], clipIn),
        dot(uMainInvViewProj[1], clipIn),
        dot(uMainInvViewProj[2], clipIn)) * invHw;
    const float sep = length(opaquePosCamRel - fragWorldCamRel);
    outShadowOverlayW = 1.0f - smoothstep(0.020f, 0.140f, sep);
    outRiggedDecalW = 1.0f - smoothstep(0.0015f, 0.0035f, sep);
    return 1.0f - smoothstep(0.004f, 0.010f, sep);
#endif
}
)") + std::string(R"(
// Wildfire Soft Particles: smoothly attenuate smoke, fire, mist, and dust particles near solid
// geometry (using the pre-alpha opaque depth snapshot on SRV 8227u) and the near camera plane.
// Fade range adapts automatically from screen-space world/UV derivatives (using the narrower
// billboard axis so thin beams/sparks stay crisp while large smoke clouds fade gently).
float firedodoComputeSoftParticleFade(
    float2 svPosXy,
    float3 fragWorldCamRel,
    float2 baseUv,
    bool isParticle)
{
    if (!isParticle ||
        ((uPunctualAndWaveBCounts.w & 2147483648u) == 0u) ||
        ((uPassModeAndFlags & 262144u) != 0u) ||
        ((uPassModeAndFlags & 0xFFu) < 4u))
    {
        return 1.0f;
    }
    if (((uEepCelestialAndWaterFlags.w & 16u) == 0u) && ((uPunctualAndWaveBCounts.w & 2048u) == 0u))
    {
        return 1.0f;
    }
    const float3 dPosDx = ddx(fragWorldCamRel);
    const float3 dPosDy = ddy(fragWorldCamRel);
    const float2 dUvDx = ddx(baseUv);
    const float2 dUvDy = ddy(baseUv);
    const float uvRateX = length(dUvDx);
    const float uvRateY = length(dUvDy);
    float particleExtentM = 0.8f;
    if (uvRateX > 1e-5f && uvRateY > 1e-5f)
    {
        particleExtentM = min(length(dPosDx) / uvRateX, length(dPosDy) / uvRateY);
    }
    else if (uvRateX > 1e-5f)
    {
        particleExtentM = length(dPosDx) / uvRateX;
    }
    else if (uvRateY > 1e-5f)
    {
        particleExtentM = length(dPosDy) / uvRateY;
    }
    if (!isfinite(particleExtentM))
    {
        particleExtentM = 0.8f;
    }
    const float fadeDistM = clamp(particleExtentM * 0.35f, 0.06f, 0.75f);
    const float particleDist = length(fragWorldCamRel);
    const float camNearFade = smoothstep(0.10f, min(0.45f, 0.10f + fadeDistM * 0.75f), particleDist);

    Texture2D<float> opaqueDepthTex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8227u];
    uint dw = 0u, dh = 0u;
    opaqueDepthTex.GetDimensions(dw, dh);
    if (dw == 0u || dh == 0u)
    {
        return camNearFade;
    }
    const int2 px = clamp(int2(svPosXy), int2(0, 0), int2(int(dw) - 1, int(dh) - 1));
    const float rawD = opaqueDepthTex.Load(int3(px, 0));
    const bool revZ = isMainReverseZActive();
    if (revZ ? (rawD <= 1e-6f) : (rawD >= 0.999999f))
    {
        return camNearFade;
    }
    const float2 uv = (float2(px) + 0.5f) / float2(float(dw), float(dh));
    const float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    const float4 h = mul(uMainInvViewProj, float4(ndc, rawD, 1.0f));
    if (!isfinite(h.w) || abs(h.w) <= 1e-7f)
    {
        return camNearFade;
    }
    const float3 opaquePosCamRel = h.xyz / h.w;
    const float depthDelta = length(opaquePosCamRel) - particleDist;
    if (depthDelta <= 0.0f)
    {
        return 0.0f;
    }
    const float sceneFade = smoothstep(0.0f, fadeDistM, depthDelta);
    return saturate(sceneFade * camNearFade);
}

void firedodoApplySoftParticleFade(
    float softFade,
    inout float3 rgb,
    inout float alpha,
    inout float glowMask)
{
    if (softFade >= 0.9999f)
    {
        return;
    }
    const float f = saturate(softFade);
    glowMask *= f;
    if ((uPassModeAndFlags & 4194304u) != 0u)
    {
        rgb = lerp(float3(1.0f, 1.0f, 1.0f), rgb, f);
        return;
    }
    if ((uPassModeAndFlags & 2097152u) != 0u)
    {
        rgb *= f;
        return;
    }
    alpha *= f;
}
)") + std::string(R"(
// Fas 4A + Phase 3/4: Client-side HairClass, 2D Structure Tensor auto-UV-tangent + coherence guard,
// Anisotropic Hair IBL (Frostbite/UE5 bent tangent normal), and compact Marschner + Dual Scattering hair BRDF.
float3 firedodoComputeHairStrandTangent(float3 N, float3 dPosDx, float3 dPosDy, float2 dUvDx, float2 dUvDy)
{
    const float det = dUvDx.x * dUvDy.y - dUvDx.y * dUvDy.x;
    float3 rawT = float3(0.0f, 0.0f, -1.0f);
    if (abs(det) > 1e-10f && isfinite(det))
    {
        const float3 bitanV = (dPosDy * dUvDx.x - dPosDx * dUvDy.x) * (1.0f / det);
        const float lenSq = dot(bitanV, bitanV);
        if (lenSq > 1e-10f && isfinite(lenSq))
        {
            rawT = bitanV * rsqrt(lenSq);
        }
    }
    if (dot(rawT, float3(0.0f, 0.0f, -1.0f)) < 0.0f)
    {
        rawT = -rawT;
    }
    float3 orthoT = rawT - N * dot(rawT, N);
    float oLenSq = dot(orthoT, orthoT);
    if (oLenSq <= 1e-8f || !isfinite(oLenSq))
    {
        const float3 fallbackAxis = (abs(N.z) < 0.92f) ? float3(0.0f, 0.0f, -1.0f) : float3(1.0f, 0.0f, 0.0f);
        orthoT = fallbackAxis - N * dot(fallbackAxis, N);
        oLenSq = max(dot(orthoT, orthoT), 1e-8f);
    }
    return orthoT * rsqrt(oLenSq);
}

#ifdef FIREDODO_SM66_BINDLESS
// Wave-uniform 2-scale golden-ratio 2D Structure Tensor over 5 fixed texture-space sites: measures
// material-level hair strand coherence in [0..1] and UV-V vs UV-U strand orientation uniformly across
// every pixel sharing the hair texture (zero per-pixel camera-tilt/mip beating streaks or 90-deg flips,
// while smooth helmets, visors, caps, horns, headphones, and cross-hatched knits stay near 0).
float3 firedodoComputeHairStrandTangentAndCoherence(
    float3 N,
    float3 dPosDx,
    float3 dPosDy,
    float2 dUvDx,
    float2 dUvDy,
    Texture2D<float4> hairTex,
    SamplerState hairSamp,
    bool hasNormMap,
    Texture2D<float4> normTex,
    float4 vertexTangentWS,
    float3 rawNormalWS,
    out float outCoherence,
    out float outAvgLuma)
{
    outCoherence = 0.0f;
    outAvgLuma = 0.25f;
    bool useUAxis = false;
    float globalJuu = 0.0f;
    float globalJvv = 0.0f;
    float globalJuv = 0.0f;
    static const float2 kHairGlobalSites[5] = {
        float2(0.24f, 0.29f), float2(0.74f, 0.33f),
        float2(0.51f, 0.49f),
        float2(0.29f, 0.71f), float2(0.76f, 0.67f)
    };
    const float3 lumaW = float3(0.2126f, 0.7152f, 0.0722f);
    uint tw = 0u, th = 0u, tMips = 1u;
    hairTex.GetDimensions(0u, tw, th, tMips);
    if (tw >= 16u && th >= 16u)
    {
        const float2 dims = float2(float(tw), float(th));
        const float gLod = clamp(float(tMips) - 7.0f, 0.0f, 2.5f);
        const float2 gStep1 = (exp2(gLod) * 1.25f) / dims;
        const float2 gStep2 = gStep1 * 1.6180339f;
        float albJuu = 0.0f, albJvv = 0.0f, albJuv = 0.0f, albLSum = 0.0f;
        [unroll]
        for (uint si = 0u; si < 5u; ++si)
        {
            const float2 sUv = kHairGlobalSites[si];
            const float sC  = dot(max(hairTex.SampleLevel(hairSamp, sUv, gLod).rgb, 0.0f), lumaW);
            const float sR1 = dot(max(hairTex.SampleLevel(hairSamp, sUv + float2(gStep1.x, 0.0f), gLod).rgb, 0.0f), lumaW);
            const float sU1 = dot(max(hairTex.SampleLevel(hairSamp, sUv + float2(0.0f, gStep1.y), gLod).rgb, 0.0f), lumaW);
            const float sR2 = dot(max(hairTex.SampleLevel(hairSamp, sUv + float2(gStep2.x, 0.0f), gLod).rgb, 0.0f), lumaW);
            const float sU2 = dot(max(hairTex.SampleLevel(hairSamp, sUv + float2(0.0f, gStep2.y), gLod).rgb, 0.0f), lumaW);
            const float gu1 = sR1 - sC, gv1 = sU1 - sC;
            const float gu2 = sR2 - sC, gv2 = sU2 - sC;
            albJuu += gu1 * gu1 + gu2 * gu2;
            albJvv += gv1 * gv1 + gv2 * gv2;
            albJuv += gu1 * gv1 + gu2 * gv2;
            albLSum += sC;
        }
        const float lC = albLSum * 0.20f;
        outAvgLuma = lC;
        const float trace = albJuu + albJvv;
        if (trace > 1e-5f)
        {
            const float diff = albJuu - albJvv;
            const float rad = sqrt(max(diff * diff + 4.0f * albJuv * albJuv, 0.0f));
            const float rawCoh = rad / max(trace, 1e-5f);
            const float relTrace = trace / max(lC * lC, 0.012f);
            const float albCoh = saturate(rawCoh) *
                smoothstep(0.000015f, 0.00022f, trace) *
                smoothstep(0.0015f, 0.016f, relTrace);
            outCoherence = albCoh;
        }
        globalJuu += albJuu;
        globalJvv += albJvv;
        globalJuv += albJuv;
    }
    if (hasNormMap)
    {
        uint nw = 0u, nh = 0u, nMips = 1u;
        normTex.GetDimensions(0u, nw, nh, nMips);
        if (nw >= 16u && nh >= 16u)
        {
            const float2 nDims = float2(float(nw), float(nh));
            const float ngLod = clamp(float(nMips) - 7.0f, 0.0f, 2.5f);
            const float2 ngStep1 = (exp2(ngLod) * 1.25f) / nDims;
            const float2 ngStep2 = ngStep1 * 1.6180339f;
            float ngJuu = 0.0f, ngJvv = 0.0f, ngJuv = 0.0f;
            [unroll]
            for (uint si = 0u; si < 5u; ++si)
            {
                const float2 sUv = kHairGlobalSites[si];
                const float2 sC  = normTex.SampleLevel(hairSamp, sUv, ngLod).xy * 2.0f - 1.0f;
                const float2 sR1 = normTex.SampleLevel(hairSamp, sUv + float2(ngStep1.x, 0.0f), ngLod).xy * 2.0f - 1.0f;
                const float2 sU1 = normTex.SampleLevel(hairSamp, sUv + float2(0.0f, ngStep1.y), ngLod).xy * 2.0f - 1.0f;
                const float2 sR2 = normTex.SampleLevel(hairSamp, sUv + float2(ngStep2.x, 0.0f), ngLod).xy * 2.0f - 1.0f;
                const float2 sU2 = normTex.SampleLevel(hairSamp, sUv + float2(0.0f, ngStep2.y), ngLod).xy * 2.0f - 1.0f;
                const float2 dnU1 = sR1 - sC, dnV1 = sU1 - sC;
                const float2 dnU2 = sR2 - sC, dnV2 = sU2 - sC;
                ngJuu += dot(dnU1, dnU1) + dot(dnU2, dnU2);
                ngJvv += dot(dnV1, dnV1) + dot(dnV2, dnV2);
                ngJuv += dot(dnU1, dnV1) + dot(dnU2, dnV2);
            }
            const float nTrace = ngJuu + ngJvv;
            if (nTrace > 1e-4f)
            {
                const float nDiff = ngJuu - ngJvv;
                const float nRad = sqrt(max(nDiff * nDiff + 4.0f * ngJuv * ngJuv, 0.0f));
                const float nRawCoh = nRad / max(nTrace, 1e-4f);
                const float normCoh = saturate(nRawCoh) * smoothstep(0.0012f, 0.018f, nTrace);
                outCoherence = max(outCoherence, normCoh);
            }
            globalJuu += ngJuu * 0.25f;
            globalJvv += ngJvv * 0.25f;
            globalJuv += ngJuv * 0.25f;
        }
    }
    const float globalTrace = globalJuu + globalJvv;
    if (globalTrace > 1e-5f)
    {
        const float gDiff = globalJuu - globalJvv;
        const float gRad = sqrt(max(gDiff * gDiff + 4.0f * globalJuv * globalJuv, 0.0f));
        const float gCoh = saturate(gRad / max(globalTrace, 1e-5f));
        // Switch to UV-U only when the whole texture unmistakably runs horizontally across UV space.
        useUAxis = (gCoh > 0.35f) && (globalJvv > globalJuu * 2.5f);
    }
    float3 rawT = float3(0.0f, 0.0f, -1.0f);
    bool gotSmoothHairT = false;
    if (abs(vertexTangentWS.w) > 0.5f)
    {
        float3 vT = vertexTangentWS.xyz - N * dot(vertexTangentWS.xyz, N);
        const float vTLenSq = dot(vT, vT);
        if (vTLenSq > 1e-8f && isfinite(vTLenSq))
        {
            vT *= rsqrt(vTLenSq);
            const float nFlip = (dot(N, rawNormalWS) < 0.0f) ? -1.0f : 1.0f;
            const float3 vB = cross(N, vT) * (vertexTangentWS.w * nFlip);
            rawT = useUAxis ? vT : vB;
            gotSmoothHairT = true;
        }
    }
    if (!gotSmoothHairT)
    {
        const float det = dUvDx.x * dUvDy.y - dUvDx.y * dUvDy.x;
        if (abs(det) > 1e-10f && isfinite(det))
        {
            const float invDet = 1.0f / det;
            const float3 candT = useUAxis
                ? ((dPosDx * dUvDy.y - dPosDy * dUvDx.y) * invDet)
                : ((dPosDy * dUvDx.x - dPosDx * dUvDy.x) * invDet);
            const float lenSq = dot(candT, candT);
            if (lenSq > 1e-10f && isfinite(lenSq))
            {
                rawT = candT * rsqrt(lenSq);
            }
        }
    }
    // Project cleanly into smooth interpolated vertex normal N's tangent plane without hard z-sign flips
    // across the crown (Marschner cuticle shift below is strictly sign-invariant to T <-> -T).
    float3 orthoT = rawT - N * dot(rawT, N);
    float oLenSq = dot(orthoT, orthoT);
    if (oLenSq <= 1e-8f || !isfinite(oLenSq))
    {
        const float3 fallbackAxis = (abs(N.z) < 0.92f) ? float3(0.0f, 0.0f, -1.0f) : float3(1.0f, 0.0f, 0.0f);
        orthoT = fallbackAxis - N * dot(fallbackAxis, N);
        oLenSq = max(dot(orthoT, orthoT), 1e-8f);
    }
    return orthoT * rsqrt(oLenSq);
}
#endif

// Frostbite/UE5 bent anisotropic normal for silky hair reflections from sky & reflection probes.
// Capped blend keeps smooth vertex normal curvature dominant so low-poly hair quads never facet.
float3 firedodoComputeHairAnisoIblNormal(float3 N, float3 T, float3 V, float anisoBlend)
{
    const float3 bRaw = cross(T, V);
    const float bLenSq = dot(bRaw, bRaw);
    if (bLenSq <= 1e-6f)
    {
        return N;
    }
    const float3 anisoN = cross(bRaw * rsqrt(bLenSq), T);
    const float aLenSq = dot(anisoN, anisoN);
    const float3 unitAniso = (aLenSq > 1e-6f) ? (anisoN * rsqrt(aLenSq)) : N;
    const float effBlend = min(saturate(anisoBlend), 0.30f);
    const float poleFade = smoothstep(0.005f, 0.12f, bLenSq);
    const float3 blended = lerp(N, unitAniso, effBlend * poleFade);
    const float blLenSq = dot(blended, blended);
    return (blLenSq > 1e-6f) ? (blended * rsqrt(blLenSq)) : N;
}

float3 firedodoEvalHairAnisoIbl(
    float3 N,
    float3 V,
    float3 hairLinAlb,
    float hairRoughness,
    float hairAnisoStrength,
    float3 iblRadiance,
    float3 ambIrradiance,
    float aoFactor)
{
    if (hairAnisoStrength <= 1e-4f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float nv = saturate(abs(dot(N, V)));
    const float fresnel = 0.046f + 0.954f * pow(1.0f - nv, 4.5f);
    const float albLuma = dot(max(hairLinAlb, 0.0f), float3(0.2126f, 0.7152f, 0.0722f));
    const float strandDepth = lerp(0.10f, 1.0f, smoothstep(0.006f, 0.16f, albLuma));
    const float3 richPigment = saturate(pow(max(hairLinAlb, 0.004f), 0.75f) * 1.12f);
    const float3 multiPigment = saturate(pow(max(hairLinAlb, 0.004f), 1.45f) * 1.35f);
    const float smoothF = 1.0f - clamp(hairRoughness, 0.20f, 0.75f);
    const float3 specIbl = max(iblRadiance, 0.0f) *
        (float3(1.0f, 1.0f, 1.0f) * (0.042f + 0.12f * fresnel) + richPigment * 0.14f) *
        (strandDepth * (0.50f + 0.50f * smoothF) * aoFactor);
    // Subtle ambient Dual-Scattering bounce so blonde/red/chestnut hair keeps rich warmth in shade.
    const float3 multiAmb = max(ambIrradiance, 0.0f) * multiPigment * (0.12f * aoFactor);
    return clamp((specIbl + multiAmb) * hairAnisoStrength, 0.0f, 2.5f);
}
)") + std::string(R"(
// Compact Marschner hair model (longitudinal + azimuthal R, TRT, backlit TT) + Dual Scattering.
float3 firedodoEvalHairAnisotropicSpec(
    float3 N,
    float3 T,
    float3 V,
    float3 L,
    float3 hairLinAlb,
    float hairRoughness,
    float strandShift,
    float hairAnisoStrength,
    float3 lightColorLin,
    float shadowVis)
{
    if (hairAnisoStrength <= 1e-4f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float3 hSum = L + V;
    const float hLenSq = dot(hSum, hSum);
    if (hLenSq <= 1e-8f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float3 H = hSum * rsqrt(hLenSq);
    const float ndlRaw = dot(N, L);
    const float wrapLight = smoothstep(-0.08f, 0.45f, ndlRaw);
    const float specLight = smoothstep(0.02f, 0.40f, ndlRaw);
    const float rEff = clamp(hairRoughness, 0.20f, 0.65f);
    const float roughT = (rEff - 0.20f) * (1.0f / 0.45f);

    // Strictly sign-invariant cuticle tilt: T1(-T) = -T1(T) so flipping T <-> -T across the crown
    // or mirrored UV islands produces zero specular step/checkerboard seams!
    const float tiltSign = clamp(dot(T, float3(0.0f, 0.0f, -1.0f)) * 3.5f, -1.0f, 1.0f);
    const float3 T1 = normalize(T + N * ((-0.055f + strandShift * 0.11f) * tiltSign));
    const float3 T2 = normalize(T + N * (( 0.110f + strandShift * 0.16f) * tiltSign));
    const float tdh1 = clamp(dot(T1, H), -1.0f, 1.0f);
    const float tdh2 = clamp(dot(T2, H), -1.0f, 1.0f);
    const float sinTH1 = sqrt(max(0.0f, 1.0f - tdh1 * tdh1));
    const float sinTH2 = sqrt(max(0.0f, 1.0f - tdh2 * tdh2));
    const float exp1 = lerp(112.0f, 52.0f, roughT);
    const float exp2 = lerp(42.0f, 20.0f, roughT);

    // Marschner azimuthal scattering plane perpendicular to strand tangent T.
    const float3 lPerp = L - T * dot(T, L);
    const float3 vPerp = V - T * dot(T, V);
    const float perpDenom = max(dot(lPerp, lPerp) * dot(vPerp, vPerp), 1e-5f);
    const float cosPhi = clamp(dot(lPerp, vPerp) * rsqrt(perpDenom), -1.0f, 1.0f);
    const float azR   = 0.58f + 0.42f * sqrt(saturate(0.5f + 0.5f * cosPhi));
    const float azTRT = 0.52f + 0.48f * saturate(0.5f + 0.5f * cosPhi);
    const float azTT  = pow(saturate(0.5f - 0.5f * cosPhi), 2.5f);

    const float nv = saturate(abs(dot(N, V)));
    const float fresnel = 0.046f + 0.954f * pow(1.0f - nv, 5.0f);
    const float albLuma = dot(max(hairLinAlb, 0.0f), float3(0.2126f, 0.7152f, 0.0722f));
    // Preserve deep shadow crevices between hair strands while letting raised strand ridges catch silky highlights
    // without magnifying per-pixel BC compression noise into grainy speckles on dark Blinn hair.
    const float strandRidge = lerp(0.78f, 1.12f, saturate(strandShift * (0.5f / 0.07f) + 0.5f));
    const float strandDepthR = lerp(0.18f, 1.0f, smoothstep(0.006f, 0.12f, albLuma)) * strandRidge;
    const float strandDepth = lerp(0.12f, 1.0f, smoothstep(0.006f, 0.16f, albLuma)) * strandRidge;
    const float3 richPigment = saturate(pow(max(hairLinAlb, 0.004f), 0.75f) * 1.12f);
    const float3 hairTint = lerp(float3(0.24f, 0.25f, 0.28f), richPigment, 0.88f);
    // Dual Scattering multiple-bounce pigment warmth for blonde/copper/brown hair volumes.
    const float3 multiPigment = saturate(pow(max(hairLinAlb, 0.004f), 1.45f) * 1.35f);

    const float3 lobeR = float3(1.0f, 1.0f, 1.0f) * (pow(sinTH1, exp1) * (0.20f + 0.30f * fresnel) * strandDepthR * azR);
    const float3 lobeTRT = hairTint * (pow(sinTH2, exp2) * 0.26f * strandDepth * azTRT);
    const float backDot = saturate(dot(V, -L));
    const float rimMask = pow(1.0f - nv, 2.5f);
    const float3 lobeTT = hairTint * ((pow(backDot, 4.0f) * 0.65f + azTT * 0.35f) * rimMask * (0.22f + 0.34f * strandDepth));
    const float3 dualScatter = multiPigment * (smoothstep(-0.20f, 0.55f, ndlRaw) * 0.12f * strandDepth);

    const float3 directSpec = ((lobeR + lobeTRT) * specLight + dualScatter * wrapLight) * shadowVis;
    // Decouple thin-edge backlit TT softly from self-shadowing so sunlit hair halos survive back-facing cards.
    const float3 backlitRim = lobeTT * lerp(0.24f, 1.0f, shadowVis);
    return clamp((directSpec + backlitRim) * lightColorLin * hairAnisoStrength, 0.0f, 3.0f);
}

// Fas 4B: Screen-space optical glass & crystal refraction using the HDR snapshot of what lies behind (SRV 8214u)
// and opaque depth foreground guard (SRV 8227u), supporting clear dispersion and frosted roughness blur.
// A pane bends the light of what is behind it, it never paints it over: the snapshot only tells how the bent ray differs
// from the straight one. Water, hair and curtains that were drawn after the snapshot stay in the picture.
void firedodoApplyGlassScreenSpaceRefraction(
    float2 svPosXy,
    float3 fragWorldCamRel,
    float3 geomN,
    float3 N,
    float3 V,
    float3 linAlbedo,
    float glassRoughness,
    float glassRefrStrength,
    float outAlpha,
    float geomCurv)
{
    if (glassRefrStrength <= 1e-4f || outAlpha <= 0.03f || outAlpha >= 0.94f)
    {
        return;
    }
    Texture2D<float4> preAlphaTex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8214u];
    SamplerState sClampUnbiased = SamplerDescriptorHeap[firedodoSamplerBankBase() + 8u];
    uint rtW = 0u, rtH = 0u;
    preAlphaTex.GetDimensions(rtW, rtH);
    if (rtW < 4u || rtH < 4u)
    {
        return;
    }
    const float2 vpSize = (uViewportAndNearZ.x > 1.0f && uViewportAndNearZ.y > 1.0f)
        ? uViewportAndNearZ.xy
        : float2(rtW, rtH);
    const float2 invVp = 1.0f / vpSize;
    const float2 screenUv = clamp(svPosXy * invVp, invVp * 0.5f, 1.0f - invVp * 0.5f);

    const float2 edgeD = min(screenUv, 1.0f - screenUv);
    const float edgeFade = smoothstep(0.005f, 0.06f, min(edgeD.x, edgeD.y));
    const float glassDist = max(length(fragWorldCamRel), 0.05f);
    const float distFade = 1.0f - smoothstep(65.0f, 120.0f, glassDist);
    const float effStr = saturate(glassRefrStrength) * edgeFade * distFade;
    if (effStr <= 1e-3f)
    {
        return;
    }

    // Flat parallel panes only shift rays by a few mm (zero angular dispersion); curved/faceted crystal
    // (geomCurv > 0) and normal-mapped wavy glass bend rays noticeably.
    const float NdotV = saturate(abs(dot(N, V)));
    const float curvFactor = smoothstep(0.0025f, 0.022f, isfinite(geomCurv) ? geomCurv : 0.0f);
    const float rippleFactor = smoothstep(0.015f, 0.18f, length(N - geomN));
    const float alphaBend = smoothstep(0.03f, 0.14f, outAlpha) * smoothstep(0.94f, 0.80f, outAlpha);
    const float bendScale = effStr * alphaBend;

    float3 refrDir = refract(-V, N, 1.0f / 1.50f);
    if (dot(refrDir, refrDir) < 1e-4f)
    {
        refrDir = -V;
    }
    // Scale normal-map ripple with camera distance up to 1.5 m so standing close to a flat pebbled
    // glass wall keeps subtle angular refraction instead of projecting a fixed 4.5 cm shift across
    // dozens of pixels.
    const float rippleScaleM = lerp(0.008f, 0.028f, curvFactor) * min(glassDist, 1.5f);
    const float3 normalRipple = (N - geomN) * rippleScaleM;
    const float flatThicknessM = 0.004f * (1.0f - NdotV);
    const float curvedThicknessM = clamp(0.012f + glassDist * 0.004f, 0.012f, 0.036f);
    const float thicknessM = lerp(flatThicknessM, curvedThicknessM, curvFactor);
    const float3 refrPos = fragWorldCamRel + (refrDir + V) * (thicknessM * bendScale) + normalRipple * bendScale;
    const float4 refrClip = mul(uMainViewProj, float4(refrPos, 1.0f));
    if (refrClip.w <= 1e-4f)
    {
        return;
    }
    float2 refrUv = float2(0.5f + 0.5f * (refrClip.x / refrClip.w), 0.5f - 0.5f * (refrClip.y / refrClip.w));
    const float maxDelta = lerp(lerp(0.0045f, 0.0075f, rippleFactor), 0.018f, curvFactor);
    const float2 rawDelta = clamp(refrUv - screenUv, float2(-maxDelta, -maxDelta), float2(maxDelta, maxDelta));
    refrUv = clamp(screenUv + rawDelta, invVp * 0.5f, 1.0f - invVp * 0.5f);

    const bool haveOpaqueDepth =
        (((uEepCelestialAndWaterFlags.w & 16u) != 0u) || ((uPunctualAndWaveBCounts.w & 2048u) != 0u));
    const bool revZ = isMainReverseZActive();
    uint depthW = 0u, depthH = 0u;
    Texture2D<float> opaqueDepthTex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8227u];
    if (haveOpaqueDepth)
    {
        opaqueDepthTex.GetDimensions(depthW, depthH);
    }
    const bool depthGuardReady = haveOpaqueDepth && (depthW >= 4u) && (depthH >= 4u);

    float2 safeRefrUv = refrUv;
    if (depthGuardReady)
    {
        const int2 dMax = int2(int(depthW) - 1, int(depthH) - 1);
        const int2 rPx = clamp(int2(refrUv * float2(depthW, depthH)), int2(0, 0), dMax);
        const float rRawD = opaqueDepthTex.Load(int3(rPx, 0));
        const bool rIsSky = revZ ? (rRawD <= 1e-6f) : (rRawD >= 0.999999f);
        if (!rIsSky)
        {
            const float2 rNdc = float2(refrUv.x * 2.0f - 1.0f, 1.0f - refrUv.y * 2.0f);
            const float4 rh = mul(uMainInvViewProj, float4(rNdc, rRawD, 1.0f));
            if (isfinite(rh.w) && abs(rh.w) > 1e-7f && length(rh.xyz / rh.w) < glassDist - 0.025f)
            {
                safeRefrUv = screenUv;
            }
        }
    }

    const float rRough = clamp(glassRoughness, 0.0f, 0.40f);
    float3 refrBgHdr = float3(0.0f, 0.0f, 0.0f);
    if (rRough > 0.08f)
    {
        const float blurRadPx = clamp((rRough - 0.06f) * 18.0f, 0.8f, 8.0f) * bendScale;
        const float2 blurRadUv = blurRadPx * invVp;
        const float ang = frac(52.9829189f * frac(dot(floor(svPosXy), float2(0.06711056f, 0.00583715f)))) * 6.2831853f;
        const float cA = cos(ang);
        const float sA = sin(ang);
        static const float2 kGlassDisc[8] = {
            float2( 0.28f,  0.14f), float2(-0.34f,  0.22f),
            float2( 0.16f, -0.44f), float2(-0.22f, -0.38f),
            float2( 0.88f,  0.34f), float2(-0.84f,  0.40f),
            float2( 0.36f, -0.88f), float2(-0.42f, -0.82f)
        };
        const float3 c0 = preAlphaTex.SampleLevel(sClampUnbiased, safeRefrUv, 0.0f).rgb;
        float3 accum = all(isfinite(c0)) ? max(c0, 0.0f) : float3(0.0f, 0.0f, 0.0f);
        float wSum = 1.0f;
        [unroll]
        for (int ti = 0; ti < 8; ++ti)
        {
            const float2 o = kGlassDisc[ti];
            const float2 ro = float2(o.x * cA - o.y * sA, o.x * sA + o.y * cA);
            const float2 tapUv = clamp(safeRefrUv + ro * blurRadUv, invVp * 0.5f, 1.0f - invVp * 0.5f);
            bool tapOk = true;
            if (depthGuardReady)
            {
                const int2 dMax = int2(int(depthW) - 1, int(depthH) - 1);
                const int2 tPx = clamp(int2(tapUv * float2(depthW, depthH)), int2(0, 0), dMax);
                const float tRawD = opaqueDepthTex.Load(int3(tPx, 0));
                const bool tIsSky = revZ ? (tRawD <= 1e-6f) : (tRawD >= 0.999999f);
                if (!tIsSky)
                {
                    const float2 tNdc = float2(tapUv.x * 2.0f - 1.0f, 1.0f - tapUv.y * 2.0f);
                    const float4 th = mul(uMainInvViewProj, float4(tNdc, tRawD, 1.0f));
                    if (isfinite(th.w) && abs(th.w) > 1e-7f && length(th.xyz / th.w) < glassDist - 0.025f)
                    {
                        tapOk = false;
                    }
                }
            }
            if (tapOk)
            {
                const float3 tapCol = preAlphaTex.SampleLevel(sClampUnbiased, tapUv, 0.0f).rgb;
                if (all(isfinite(tapCol)))
                {
                    accum += max(tapCol, 0.0f);
                    wSum += 1.0f;
                }
            }
        }
        refrBgHdr = accum * (1.0f / max(wSum, 1.0f));
    }
    else
    {
        const float3 cC = preAlphaTex.SampleLevel(sClampUnbiased, safeRefrUv, 0.0f).rgb;
        if (!all(isfinite(cC)))
        {
            return;
        }
        // Subtle prismatic dispersion strictly on curved/faceted crystal (zero on flat panes),
        // with foreground opaque depth guards on both R and B taps.
        const float2 dispUv = (safeRefrUv - screenUv) * (0.045f * curvFactor);
        if (dot(dispUv, dispUv) > 1e-10f)
        {
            float2 uvR = clamp(safeRefrUv + dispUv, invVp * 0.5f, 1.0f - invVp * 0.5f);
            float2 uvB = clamp(safeRefrUv - dispUv, invVp * 0.5f, 1.0f - invVp * 0.5f);
            if (depthGuardReady)
            {
                const int2 dMax = int2(int(depthW) - 1, int(depthH) - 1);
                const int2 pxR = clamp(int2(uvR * float2(depthW, depthH)), int2(0, 0), dMax);
                const float dR = opaqueDepthTex.Load(int3(pxR, 0));
                const bool skyR = revZ ? (dR <= 1e-6f) : (dR >= 0.999999f);
                if (!skyR)
                {
                    const float4 hR = mul(uMainInvViewProj, float4(uvR.x * 2.0f - 1.0f, 1.0f - uvR.y * 2.0f, dR, 1.0f));
                    if (isfinite(hR.w) && abs(hR.w) > 1e-7f && length(hR.xyz / hR.w) < glassDist - 0.025f)
                    {
                        uvR = safeRefrUv;
                    }
                }
                const int2 pxB = clamp(int2(uvB * float2(depthW, depthH)), int2(0, 0), dMax);
                const float dB = opaqueDepthTex.Load(int3(pxB, 0));
                const bool skyB = revZ ? (dB <= 1e-6f) : (dB >= 0.999999f);
                if (!skyB)
                {
                    const float4 hB = mul(uMainInvViewProj, float4(uvB.x * 2.0f - 1.0f, 1.0f - uvB.y * 2.0f, dB, 1.0f));
                    if (isfinite(hB.w) && abs(hB.w) > 1e-7f && length(hB.xyz / hB.w) < glassDist - 0.025f)
                    {
                        uvB = safeRefrUv;
                    }
                }
            }
            const float cR = preAlphaTex.SampleLevel(sClampUnbiased, uvR, 0.0f).r;
            const float cB = preAlphaTex.SampleLevel(sClampUnbiased, uvB, 0.0f).b;
            refrBgHdr = float3(
                isfinite(cR) ? max(cR, 0.0f) : max(cC.r, 0.0f),
                max(cC.g, 0.0f),
                isfinite(cB) ? max(cB, 0.0f) : max(cC.b, 0.0f));
        }
        else
        {
            refrBgHdr = max(cC, 0.0f);
        }
    }

    const float3 straightHdr = preAlphaTex.Load(int3(int2(screenUv * float2(rtW, rtH)), 0)).rgb;
    if (!all(isfinite(refrBgHdr)) || !all(isfinite(straightHdr)))
    {
        return;
    }
    const float3 glassTint = lerp(
        float3(1.0f, 1.0f, 1.0f),
        clamp(sqrt(max(linAlbedo, 0.04f)) * 1.05f, 0.15f, 1.0f),
        saturate(outAlpha * 0.85f));
    const float refrCov = smoothstep(0.03f, 0.06f, outAlpha) * smoothstep(0.94f, 0.84f, outAlpha) * effStr;
    // Where the bent ray is darker the pane lets through less, where it is lighter the difference is added.
    // straight * share + beside is the bent ray, so a pane with nothing in between shows exactly that.
    const float3 straight = max(straightHdr, 0.0f);
    const float3 share = saturate(refrBgHdr / max(straight, 1e-5f));
    const float3 beside = max(refrBgHdr - straight, 0.0f);
    gFiredodoGlassLetsThrough = lerp(float3(1.0f, 1.0f, 1.0f), glassTint * share, refrCov);
    gFiredodoGlassFromBeside = glassTint * beside * refrCov;
}
)") + std::string(R"(

// R83 (B11): Sample XeGTAO world-space bent normal packed in .gba of slot 8226 for IBL irradiance & specular occlusion.
float3 firedodoSampleScreenGtaoBentNormal(float2 svPosXy, float3 fallbackN, out float outBentConf)
{
    outBentConf = 0.0f;
    if (((uPassModeAndFlags & 262144u) != 0u) || ((uPassModeAndFlags & 0xFFu) >= 4u) ||
        ((uPunctualAndWaveBCounts.w & 64u) == 0u))
    {
        return fallbackN;
    }
    const float effect = saturate(uGtaoAndDebugAlphaParams.y);
    if (effect <= 1e-4f)
    {
        return fallbackN;
    }
    Texture2D<float4> gtaoTex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8226u];
    float2 invSize = uGtaoAndDebugAlphaParams.zw;
    if (invSize.x <= 1e-7f || invSize.y <= 1e-7f)
    {
        invSize = (uViewportAndNearZ.x > 0.5f && uViewportAndNearZ.y > 0.5f)
            ? rcp(uViewportAndNearZ.xy)
            : float2(1.0f / 1920.0f, 1.0f / 1080.0f);
    }
    const float2 halfTexel = 0.5f * invSize;
    const float2 uv = clamp(svPosXy * invSize, halfTexel, 1.0f - halfTexel);
    SamplerState sClampUnbiased = SamplerDescriptorHeap[firedodoSamplerBankBase() + 8u];
    const float4 gtaoRgba = gtaoTex.SampleLevel(sClampUnbiased, uv, 0.0f);
    const float3 rawBent = gtaoRgba.gba * 2.0f - 1.0f;
    const float bLenSq = dot(rawBent, rawBent);
    if (bLenSq > 0.25f && isfinite(bLenSq))
    {
        const float3 unitBent = rawBent * rsqrt(bLenSq);
        if (dot(unitBent, fallbackN) > 0.05f)
        {
            outBentConf = effect;
            return normalize(lerp(fallbackN, unitBent, effect * 0.75f));
        }
    }
    return fallbackN;
}

uint firedodoGetDebugAlphaMetaFlags()
{
    if ((uPassModeAndFlags & 0xFFu) == 2u)
    {
        return 0u;
    }
    return gDrawPackets[gFiredodoActiveDrawPacketIndex].metaPacked.x & (256u | 512u | 1024u);
}
)") + std::string(R"(
precise float4 applyBindlessClipDepthBias(
    precise float4 basePosCS,
    uint matFlags,
    float litAlphaCutoff,
    bool reverseZ)
{
    precise float4 posCS = basePosCS;
    const bool isGltfPbr = (matFlags & 32u) != 0u;
    const bool isPbrAlphaBlend = (matFlags & (32u | 16u)) == (32u | 16u);
    if (isPbrAlphaBlend && (matFlags & 128u) == 0u && posCS.w > 0.25f)
    {
        float wClamped = clamp(posCS.w, 0.5f, 80.0f);
        const float pbrDecalBias = 0.00006f / wClamped + 0.0000003f * wClamped;
        posCS.z = reverseZ ? min(posCS.w, posCS.z + pbrDecalBias)
                           : max(0.0f, posCS.z - pbrDecalBias);
    }
    const bool legacyNearGeometry = (matFlags & (524288u | 16u | 32u | 128u)) == (524288u | 16u);
    if (!legacyNearGeometry && !isGltfPbr && (matFlags & 128u) == 0u && posCS.w > 0.25f && (((matFlags & 16u) != 0u) || litAlphaCutoff > 0.0f))
    {
        bool isAlphaBlend = ((matFlags & 16u) != 0u);
        float wClamped = clamp(posCS.w, 0.5f, 80.0f);
        float zPullNear = isAlphaBlend ? 0.00006f : 0.00008f;
        float zPullFar = 0.0000003f;
        const float bias = zPullNear / wClamped + zPullFar * wClamped;
        posCS.z = reverseZ ? min(posCS.w, posCS.z + bias)
                           : max(0.0f, posCS.z - bias);
    }
    return posCS;
}

#else // !FIREDODO_SM66_BINDLESS
)") + std::string(R"(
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
    float4 uLocalProbeCountAndParams;
    float4 uLocalProbePosAndRadius[8];
    float4 uLocalProbeExtentsAndAmbiance[8];
    float4 uEepSunColorAndIntensity;
    float4 uEepAmbientColorAndProbeAmb;
    float4 uEepSkyZenithAndMoon;
    float4 uEepSkyHorizonAndHaze;
    float4 uEepCloudColorAndDensity;
    float4 uEepWaterFogColorAndDensity;
    float4 uReflectionProbePosRadius;
    float4 uReflectionProbeParams;
    float4 uPbrSelectedLightAndClassicMode;
    float4 uPbrAmbientAndCloudShadow;
    float4 uPbrBlueDensityAndHazeDensity;
    float4 uPbrScalesAndDensity;
    float4 uPbrSelectedWorldLightAndLightnormY;
    row_major float4x4 uCsmViewProj[4];
    row_major float4x4 uMainViewProj;
    row_major float4x4 uMainInvViewProj;
    row_major float4x4 uPlanarMirrorViewProj;
    float4 uPlanarMirrorPlaneAndActive;
    float4 uPlanarMirrorParams;
    uint4  uPunctualAndWaveBCounts;
    uint4  uEepSkyTexSlots;
    float4 uEepCloudScrollAndScale;
    float4 uEepMoonDirAndPhase;
    float4 uEepStarAndCelestialParams;
    float4 uEepSunBasisUpAndScale;
    float4 uEepMoonBasisUpAndScale;
    float4 uMultiProbeMipAndFlags[4];
    float4 uGtaoAndDebugAlphaParams;
    float4 uEepRawBlueHorizonAndHazeHorizon;
    float4 uEepRawBlueDensityAndHazeDensity;
    float4 uEepRawSunlightAndDensityMult;
    float4 uEepRawMoonlightAndDistMult;
    float4 uEepRawAmbientAndMaxY;
    float4 uEepGlowAndSunMoonFactor;
    float4 uEepCloudPosDensity1;
    float4 uEepCloudPosDensity2;
    float4 uEepRawCloudColorAndStarGated;
    float4 uEepWaterFogColorAndDensityRaw;
    float4 uEepUnderwaterFogParams;
    uint4  uEepCelestialAndWaterFlags;
    float4 uWaterCausticsAndShadowDetailParams;
    float4 uClusteredAndSpecularAaParams;
    float4 uRtxShadowParams;
    float4 uWaveDVisualParams;
    uint4  uMipFeedbackParams;
    float4 uLocalProbeInvQuat[8];
    float4 uEepWaterWaveDirs;
    float4 uEepWaterNormalAndFresnel;
    float4 uEepWaterRefractAndBlur;
    float4 uWeatherWaterAndWaveParams;
    float4 uWeatherWindAndFrontParams;
    float4 uWeatherSurfaceParams;
    float4 uWeatherShelterBounds;
    float4 uWeatherFrontGeo;
    float4 uWeatherFrontTiming;
    float4 uWeatherCloudMapParams;
    float4 uWeatherVolCloudAndLightningParams;
    float4 uWaterDenseGridParams;
    float4 uWaterTerrainHeightParams;
    float4 uDxrPhase2Params;
    float4 uWaterSeaShape;
    float4 uWaterSeaLook;
    float4 uWaterGlintAndFftParams;
    float4 uWaterFoamMiddle;
    float4 uWeatherSnowTrailParams;
    float4 uWeatherFlowRainParams;
    float4 uWaterRegionWaveUvOffset;
    float4 uWeatherTempParams;
    float4 uWeatherThermalExtraParams;
    float4 uWeatherRegionOriginXY;
    float4 uSkinLookParams;
    float4 uAirLightRow[3]; // clip x, y and w in the view of the grid of air light
    float4 uAirLightParams; // x=ambient light that is enough for the room light (0: no grid), y=slot of the grid, z=smallest share of the sky light, w=room light
    float4 uWaterSeaDirAndFoamShift; // xy=where the waves go, zw=place in the floating foam = place in the resting water - this
    float4 uWaterStreakAxisAndShift; // xy=across the white streaks (patterns per m), zw=place in their pattern - this
    float4 uWaterHiddenSlope[2]; // slope variance of the waves that disappear in a pixel that covers 0.04, 0.12, 0.36 .. 87.5 m
    float4 uWaterFarLand; // the far map of the land: xy=corner, z=1/width (0: none). The near one is uWaterTerrainHeightParams
    float4 uWeatherDaylight; // the light under the clouds of the weather: rgb=on a white level surface (linear), w=how closed they are (0: the region's own light)
    float4 uWeatherDaylightShares; // x=share of it from the sky, y=share of the sun's disc that is seen, z=old skies: what is left of the sun where it is not sRGB, w=what the ground throws back
    float4 uSkinDetailParams;      // x=ear/finger backlit transmission strength, y=skin dual-normal strength, z=fur/fluff strength, w=eye cornea gloss strength
    float4 uWaterAvatarNoFoam[16]; // xy=region XY, z=radius (m), w=1 active (suppress shoreline contact foam around avatars)
};

Texture2D<float4>      tAlbedoMap : register(t0);
Texture2DArray<float>  tShadowMap : register(t1);
Texture2D tNormalMap : register(t2);
Texture2D tOrmMap : register(t3);
Texture2D tEmissiveMap : register(t4);
#ifdef FIREDODO_PBR_EMISSIVE_RGB
cbuffer PbrEmissiveConstants : register(b2)
{
    float4 uPbrEmissiveRgb;
};
#endif
TextureCube<float4> tReflectionProbeCube : register(t5);
#ifdef FIREDODO_PBR_CAPTURED_IBL
TextureCube<float4> tIrradianceProbeCube : register(t8);
Texture2D<float2> tBrdfLut : register(t6);
#endif
SamplerState sLinearWrap : register(s0);
SamplerState sLinearClamp : register(s1);
#ifdef FIREDODO_PBR_ROLE_UV
struct RoleUvTransform { float3 rowU; float3 rowV; };
StructuredBuffer<RoleUvTransform> tRoleUvTransforms : register(t7);
float2 applyRoleUv(RoleUvTransform transform, float2 uv)
{
    const float3 input = float3(uv, 1.0f);
    return float2(dot(transform.rowU, input), dot(transform.rowV, input));
}
#endif

bool isMainReverseZActive()
{
#ifdef FIREDODO_NATIVE_MAIN_REVERSE_Z
    return true;
#else
    return false;
#endif
}

float4 firedodoSampleAlbedoWrap(float2 uv) { return tAlbedoMap.Sample(sLinearWrap, uv); }
float4 firedodoSampleAlbedoGrad(float2 uv, float2 ddxUv, float2 ddyUv) { return tAlbedoMap.SampleGrad(sLinearWrap, uv, ddxUv, ddyUv); }
float4 firedodoSampleAlbedoBias(float2 uv, float mipBias) { return tAlbedoMap.SampleBias(sLinearWrap, uv, mipBias); }
float4 firedodoSampleAlbedoClamp(float2 uv) { return tAlbedoMap.Sample(sLinearClamp, uv); }
float4 firedodoSampleNormalWrap(float2 uv, float2 ddxUv, float2 ddyUv) { return tNormalMap.SampleGrad(sLinearWrap, uv, ddxUv, ddyUv); }
float4 firedodoSampleNormalLevel0(float2 uv) { return tNormalMap.SampleLevel(sLinearWrap, uv, 0.0f); }
float2 firedodoGetNormalDimensions()
{
    uint w = 0u, h = 0u;
    tNormalMap.GetDimensions(w, h);
    return float2((w > 0u) ? float(w) : 128.0f, (h > 0u) ? float(h) : 128.0f);
}
bool firedodoHasNonDefaultNormalMap()
{
    uint w = 0u, h = 0u;
    tNormalMap.GetDimensions(w, h);
    return (w > 32u || h > 32u);
}
float4 firedodoSampleOrmWrap(float2 uv, float2 ddxUv, float2 ddyUv) { return tOrmMap.SampleGrad(sLinearWrap, uv, ddxUv, ddyUv); }
float4 firedodoSampleEmissiveWrap(float2 uv, float2 ddxUv, float2 ddyUv) { return tEmissiveMap.SampleGrad(sLinearWrap, uv, ddxUv, ddyUv); }
float2 firedodoGetAlbedoDimensions()
{
    uint w = 0u, h = 0u;
    tAlbedoMap.GetDimensions(w, h);
    return float2((w > 0u) ? float(w) : 512.0f, (h > 0u) ? float(h) : 512.0f);
}
float  firedodoLoadShadowTexel(int2 xy, int cascadeIdx) { return tShadowMap.Load(int4(xy.x, xy.y, cascadeIdx, 0)); }
float4 firedodoSampleReflProbeCubeLevel(float3 dir, float lod) { return tReflectionProbeCube.SampleLevel(sLinearClamp, dir, lod); }
#ifdef FIREDODO_PBR_CAPTURED_IBL
float4 firedodoSampleIrrProbeCubeLevel(float3 dir, float lod) { return tIrradianceProbeCube.SampleLevel(sLinearClamp, dir, lod); }
float2 firedodoSampleBrdfLutLevel(float2 uv) { return tBrdfLut.SampleLevel(sLinearClamp, uv, 0.0f).rg; }
#endif
float firedodoSampleScreenGtao(float2 svPosXy, float allowAlphaWeight = 0.0f) { return 1.0f; }
float firedodoComputeCoplanarOpaqueOverlayWeight(float2 svPosXy, float3 fragWorldCamRel, out float outShadowOverlayW, out float outRiggedDecalW, float fragClipW = 0.0f, float fragCamDist = 0.0f) { outShadowOverlayW = 0.0f; outRiggedDecalW = 0.0f; return 0.0f; }
float firedodoComputeSoftParticleFade(float2 svPosXy, float3 fragWorldCamRel, float2 baseUv, bool isParticle) { return 1.0f; }
void firedodoApplySoftParticleFade(float softFade, inout float3 rgb, inout float alpha, inout float glowMask) {}
float3 firedodoComputeHairStrandTangent(float3 N, float3 dPosDx, float3 dPosDy, float2 dUvDx, float2 dUvDy) { return float3(0.0f, 0.0f, -1.0f); }
float3 firedodoComputeHairAnisoIblNormal(float3 N, float3 T, float3 V, float anisoBlend) { return N; }
float3 firedodoEvalHairAnisoIbl(float3 N, float3 V, float3 hairLinAlb, float hairRoughness, float hairAnisoStrength, float3 iblRadiance, float3 ambIrradiance, float aoFactor) { return float3(0.0f, 0.0f, 0.0f); }
float3 firedodoEvalHairAnisotropicSpec(float3 N, float3 T, float3 V, float3 L, float3 hairLinAlb, float hairRoughness, float strandShift, float hairAnisoStrength, float3 lightColorLin, float shadowVis) { return float3(0.0f, 0.0f, 0.0f); }
void firedodoApplyGlassScreenSpaceRefraction(float2 svPosXy, float3 fragWorldCamRel, float3 geomN, float3 N, float3 V, float3 linAlbedo, float glassRoughness, float glassRefrStrength, float outAlpha) {}
float3 firedodoSampleScreenGtaoBentNormal(float2 svPosXy, float3 fallbackN, out float outBentConf) { outBentConf = 0.0f; return fallbackN; }
uint  firedodoGetDebugAlphaMetaFlags() { return 0u; }

#endif // FIREDODO_SM66_BINDLESS

float firedodoHash3d(int3 p)
{
    uint h = uint(p.x) * 374761393u + uint(p.y) * 668265263u + uint(p.z) * 2147483647u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    h = h ^ (h >> 16u);
    return float(h & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

int3 firedodoHashedAlphaCell(float3 worldCamRel, float3 cameraOrigin, float scale)
{
    // Exact power-of-two modular reduction into [0, 4096) cells so Hashed Alpha keeps full FP32
    // sub-millimeter precision even in Z=4000m skyboxes and at extreme close-up zoom.
    const float invPeriod = scale * (1.0f / 4096.0f);
    const float3 u = frac(worldCamRel * invPeriod + frac(cameraOrigin * invPeriod));
    return int3(floor(u * 4096.0f)) & 4095;
}

float firedodoHashedAlphaThreshold(float3 worldCamRel, float3 cameraOrigin, uint frameIndex)
{
    const float lenX = length(ddx(worldCamRel));
    const float lenY = length(ddy(worldCamRel));
    // Use the narrower screen-space tangent footprint (capped at 20x anisotropy) so grazing curved
    // hair partings keep 1-pixel stochastic cells instead of stretching into coarse blocky strips.
    const float effDeriv = max(max(min(lenX, lenY), max(lenX, lenY) * 0.05f), 1e-6f);
    const float pixScale = clamp(1.5f / effDeriv, 1.0f, 1048576.0f);
    const float log2Scale = log2(pixScale);
    const float2 pixScales = float2(exp2(floor(log2Scale)), exp2(ceil(log2Scale)));
    const float2 hashPair = float2(
        firedodoHash3d(firedodoHashedAlphaCell(worldCamRel, cameraOrigin, pixScales.x)),
        firedodoHash3d(firedodoHashedAlphaCell(worldCamRel, cameraOrigin, pixScales.y)));
    const float lerpFactor = frac(log2Scale);
    const float x = lerp(hashPair.x, hashPair.y, lerpFactor);
    const float a = min(lerpFactor, 1.0f - lerpFactor);
    float threshold = hashPair.x;
    if (a >= 1e-4f)
    {
        const float oneMinusA = 1.0f - a;
        const float denom = 2.0f * a * oneMinusA;
        const float c0 = (x * x) / denom;
        const float c1 = (x - 0.5f * a) / oneMinusA;
        const float omx = 1.0f - x;
        const float c2 = 1.0f - ((omx * omx) / denom);
        threshold = (x < oneMinusA) ? ((x < a) ? c0 : c1) : c2;
    }
    const float temporalOffset = frac(float(frameIndex & 1023u) * 0.61803398875f);
    return clamp(frac(threshold + temporalOffset), 1e-4f, 0.9999f);
}

float firedodoRelaxCutoutCutoffForMip(
    float alphaCutoff,
    float2 dUvDx,
    float2 dUvDy,
    float2 texDims,
    float camDist)
{
    const float2 dxTex = dUvDx * texDims;
    const float2 dyTex = dUvDy * texDims;
    const float maxFootSq = max(dot(dxTex, dxTex), dot(dyTex, dyTex));
    const float estMip = 0.5f * log2(max(maxFootSq, 1e-8f));
    const float mipRelax = saturate((estMip - 1.0f) * 0.30f);
    const float distRelax = saturate((camDist - 28.0f) * 0.015f) * 0.65f;
    const float relaxT = max(mipRelax, distRelax);
    return lerp(alphaCutoff, min(alphaCutoff, max(0.32f, alphaCutoff * 0.65f)), relaxT);
}

)") + std::string(firedodo_d3d12_cutover::firedodoGetWaterCausticsHlsl()) + std::string(R"(
float firedodoCloudShadowHash(float2 p)
{
    float3 p3 = frac(float3(p.xyx) * 0.1031f);
    p3 += dot(p3, p3.yzx + 33.33f);
    return frac((p3.x + p3.y) * p3.z);
}

float firedodoCloudShadowNoise(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    float2 u = f * f * (3.0f - 2.0f * f);
    float a = firedodoCloudShadowHash(i);
    float b = firedodoCloudShadowHash(i + float2(1.0f, 0.0f));
    float c = firedodoCloudShadowHash(i + float2(0.0f, 1.0f));
    float d = firedodoCloudShadowHash(i + float2(1.0f, 1.0f));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float firedodoEvalCloudShadowFactor(float3 worldCamRel, float3 lightDir)
{
    if ((uPunctualAndWaveBCounts.w & 1048576u) == 0u)
    {
        return 1.0f;
    }
    const float strength = clamp(uWaveDVisualParams.x, 0.0f, 1.0f);
    if (strength <= 1e-3f)
    {
        return 1.0f;
    }
    const float weatherCov = saturate(uWeatherWaterAndWaveParams.y);
    const float enhStr = clamp(uWeatherWindAndFrontParams.z, 0.0f, 1.5f);
    const float rawCloudScale = uEepCloudScrollAndScale.z;
    const float eepCloudShadow = saturate(uEepCloudPosDensity1.w);
    const float cloudDens1 = max(uEepCloudPosDensity1.z, 0.0f);
    const bool eepHasClouds = (rawCloudScale >= 0.001f) && (eepCloudShadow > 0.001f || cloudDens1 > 0.001f);
    if (!eepHasClouds && weatherCov <= 0.01f)
    {
        return 1.0f;
    }
    const float effCloudScale = (weatherCov > 0.01f) ? max(rawCloudScale, 0.42f) : rawCloudScale;
    const float effCloudShadow = max(eepCloudShadow, weatherCov);
    const float effCloudDens1 = (weatherCov > 0.01f) ? max(cloudDens1, 1.0f) : cloudDens1;
    const float effStrength = clamp(strength * (eepHasClouds ? (1.0f + enhStr * 0.15f) : 1.0f), 0.0f, 1.0f);
    const float3 worldPos = worldCamRel + uCameraOriginAndTime.xyz;
    const float cloudAltitude = clamp(uEepRawAmbientAndMaxY.w * 0.22f, 180.0f, 420.0f);
    const float denom = max(0.14f, abs(lightDir.z));
    const float distToClouds = max(0.0f, cloudAltitude - worldPos.z);
    const float2 cloudProjOffset = (lightDir.xy / denom) * distToClouds;
#ifdef FIREDODO_SM66_BINDLESS
    // Weather Phase 4 (Section 5D): Dedicated world-space 2D Cloud Coverage Map (SRV 8253u)
    // keeps terrain/building/water cloud shadows 100% synced with volumetric 3D clouds & coastal fronts.
    if (((uPunctualAndWaveBCounts.w & 134217728u) != 0u) && (uWeatherCloudMapParams.z > 1e-6f) && (uWeatherCloudMapParams.w > 1e-3f))
    {
        Texture2D<float> weatherCloudMap = ResourceDescriptorHeap[uSrvHeapFrameBase + 8253u];
        SamplerState wrapSamp = SamplerDescriptorHeap[firedodoSamplerBankBase() + 0u];
        const float2 cmUv = (worldPos.xy + cloudProjOffset - uWeatherCloudMapParams.xy) * uWeatherCloudMapParams.z + 0.5f;
        const float mapCov = saturate(weatherCloudMap.SampleLevel(wrapSamp, cmUv, 0.0f));
        const float maxDarkCap = (weatherCov > 0.05f) ? 0.78f : 0.48f;
        const float maxDark = clamp(effStrength * saturate(uWeatherCloudMapParams.w) * maxDarkCap, 0.0f, maxDarkCap);
        return 1.0f - mapCov * maxDark;
    }
#endif
    const float2 rawPos1 = uEepCloudPosDensity1.xy;
    const float2 rawScroll = uEepCloudScrollAndScale.xy;
    const bool scrollHasPos1 = (dot(rawPos1, rawPos1) > 1e-8f) &&
                               (abs(rawScroll.x - rawPos1.x) < 1e-5f) &&
                               (abs(rawScroll.y - rawPos1.y) < 1e-5f);
    const float2 cloudPos1 = scrollHasPos1 ? rawScroll : (rawPos1 + rawScroll);
    const float invScale = 0.00085f / max(0.12f, effCloudScale);
    const float2 baseCloudUv = (worldPos.xy + cloudProjOffset) * invScale;
    float cloudMask = 0.0f;
#ifdef FIREDODO_SM66_BINDLESS
    if (uEepSkyTexSlots.x >= 6u)
    {
        // Sample the actual SL EEP cloud noise texture (2 octaves matching cloudsF.glsl)
        Texture2D<float4> cloudTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(uEepSkyTexSlots.x, 32767u))];
        SamplerState wrapSamp = SamplerDescriptorHeap[firedodoSamplerBankBase() + 0u];
        const float n1 = cloudTex.SampleLevel(wrapSamp, baseCloudUv + cloudPos1, 0.0f).r;
        const float n2 = cloudTex.SampleLevel(wrapSamp, baseCloudUv * 16.0f + uEepCloudPosDensity2.xy, 0.0f).r;
        const float detailDens = max(uEepCloudPosDensity2.z, 0.0f);
        const float rawDensity = saturate(n1 * effCloudDens1 + (n2 - 0.5f) * detailDens * 0.55f);
        const float covGate = clamp(0.68f - effCloudShadow * 0.42f, 0.14f, 0.72f);
        cloudMask = smoothstep(covGate - 0.16f, covGate + 0.20f, rawDensity);
    }
    else
#endif
    {
        float2 p = baseCloudUv * 1.4f + cloudPos1;
        float fbm = 0.0f;
        float amp = 0.5f;
        float2x2 rot = float2x2(0.80f, -0.60f, 0.60f, 0.80f);
        [unroll]
        for (int i = 0; i < 4; ++i)
        {
            fbm += amp * firedodoCloudShadowNoise(p);
            p = mul(rot, p) * 2.02f + float2(17.1f, 31.7f);
            amp *= 0.5f;
        }
        const float coverage = clamp(max(effCloudShadow * 0.90f, saturate(uEepCloudColorAndDensity.w) * 0.65f), 0.02f, 0.90f);
        const float threshold = 0.72f - coverage * 0.45f;
        cloudMask = smoothstep(threshold - 0.18f, threshold + 0.18f, fbm);
    }
    const float eepWeight = saturate(max(effCloudShadow, saturate(effCloudDens1 * 0.35f)));
    const float maxDarkness = clamp(effStrength * eepWeight * 0.78f, 0.0f, 0.78f);
    return 1.0f - cloudMask * maxDarkness;
}
)") + std::string(R"(
// Weather Phase 3: Procedural value noise, 2-layer raindrop ripples, roof shelter PCF occlusion,
// coastal squall trailing wet wake, PBR wetness/puddles, and snow cover with avatar masking.
float firedodoWeatherHash21(float2 p)
{
    float3 p3 = frac(float3(p.xyx) * 0.1031f);
    p3 += dot(p3, p3.yzx + 33.33f);
    return frac((p3.x + p3.y) * p3.z);
}

float firedodoWeatherNoise2D(float2 p)
{
    const float2 i = floor(p);
    const float2 f = frac(p);
    const float2 u = f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f);
    const float a = firedodoWeatherHash21(i);
    const float b = firedodoWeatherHash21(i + float2(1.0f, 0.0f));
    const float c = firedodoWeatherHash21(i + float2(0.0f, 1.0f));
    const float d = firedodoWeatherHash21(i + float2(1.0f, 1.0f));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float firedodoWeatherNoise2DPeriodic(float2 p, float period)
{
    const float2 i = floor(p);
    const float2 f = frac(p);
    const float2 u = f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f);
    const float2 i0  = i - floor(i / period) * period;
    const float2 i1x = (i + float2(1.0f, 0.0f)) - floor((i + float2(1.0f, 0.0f)) / period) * period;
    const float2 i1y = (i + float2(0.0f, 1.0f)) - floor((i + float2(0.0f, 1.0f)) / period) * period;
    const float2 i11 = (i + float2(1.0f, 1.0f)) - floor((i + float2(1.0f, 1.0f)) / period) * period;
    const float a = firedodoWeatherHash21(i0);
    const float b = firedodoWeatherHash21(i1x);
    const float c = firedodoWeatherHash21(i1y);
    const float d = firedodoWeatherHash21(i11);
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float firedodoWeatherEvalPuddleNoise(float2 worldXY)
{
    // Fynd 8: Seamless across all 256m region borders (2048m periodic UV + Pythagorean integer rotation (12,-5; 5,12)).
    const float2 gUv = frac((worldXY + uWeatherRegionOriginXY.xy) * (1.0f / 2048.0f));
    const float2x2 rotPudInt = float2x2(12.0f, -5.0f, 5.0f, 12.0f);
    return 0.65f * firedodoWeatherNoise2DPeriodic(gUv * 288.0f, 288.0f) +
           0.35f * firedodoWeatherNoise2DPeriodic(mul(rotPudInt, gUv * 64.0f), 64.0f);
}

float2 firedodoWeatherSurfRainRipples(float2 worldXY, float timeSec, float strength)
{
    if (strength <= 1e-3f)
    {
        return float2(0.0f, 0.0f);
    }
    float2 acc = float2(0.0f, 0.0f);
    [unroll]
    for (int layer = 0; layer < 2; ++layer)
    {
        const float cellScale = (layer == 0) ? 1.55f : 2.85f;
        const float2 p = worldXY * cellScale + float2(float(layer) * 19.3f, float(layer) * 11.7f);
        const float2 cell = floor(p);
        const float2 f = frac(p);
        const float h0 = firedodoWeatherHash21(cell);
        const float h1 = firedodoWeatherHash21(cell + float2(37.1f, 17.3f));
        const float h2 = firedodoWeatherHash21(cell + float2(91.7f, 53.9f));
        const float age = frac(timeSec * (1.20f + 0.45f * h2) + h0);
        const float2 center = float2(0.32f + 0.36f * h1, 0.32f + 0.36f * h2);
        const float2 d = f - center;
        const float r = length(d);
        const float ringR = age * 0.28f;
        const float band = exp(-pow((r - ringR) * 19.0f, 2.0f));
        const float wave = sin((r - ringR) * 34.0f) * band * (1.0f - age) * (1.0f - age);
        const float2 dir = (r > 1e-4f) ? (d / r) : float2(0.0f, 0.0f);
        acc += dir * (wave * ((layer == 0) ? 0.16f : 0.11f));
    }
    return acc * strength;
}

float firedodoEvalWeatherShelterExposure(float3 worldPos)
{
    const uint surfFlags = uint(uWeatherSurfaceParams.w + 0.5f);
    if ((surfFlags & 1u) == 0u || uWeatherShelterBounds.w <= 1.0f)
    {
        return 1.0f;
    }
#ifdef FIREDODO_SM66_BINDLESS
    if (worldPos.z >= uWeatherShelterBounds.z)
    {
        return 1.0f;
    }
    const float2 driftN = float2(
        firedodoWeatherNoise2D(worldPos.xy * 1.45f + float2(7.3f, 2.1f)) - 0.5f,
        firedodoWeatherNoise2D(worldPos.xy * 1.45f + float2(-4.1f, 11.7f)) - 0.5f);
    const float2 jitteredXY = worldPos.xy + driftN * 0.22f;
    const float2 sUv = float2(
        (jitteredXY.x - uWeatherShelterBounds.x) * (1.0f / 64.0f) + 0.5f,
        0.5f - (jitteredXY.y - uWeatherShelterBounds.y) * (1.0f / 64.0f));
    if (sUv.x <= 0.01f || sUv.x >= 0.99f || sUv.y <= 0.01f || sUv.y >= 0.99f)
    {
        return 1.0f;
    }
    Texture2D<float> shelterTex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8252u];
    SamplerComparisonState sShelterCmp = SamplerDescriptorHeap[firedodoSamplerBankBase() + 6u];
    const float invRange = rcp(max(uWeatherShelterBounds.w, 1.0f));
    const float refD = clamp((uWeatherShelterBounds.z - (worldPos.z + 0.35f)) * invRange, 0.0f, 0.9995f);
    const float2 radUv = float2(2.65f / 512.0f, 2.65f / 512.0f);
    const float rotA = firedodoWeatherNoise2D(worldPos.xy * 0.65f) * 6.2831853f;
    float sR = 0.0f, cR = 1.0f;
    sincos(rotA, sR, cR);
    static const float2 kShelterDisk[8] = {
        float2( 0.42f,  0.14f), float2(-0.38f,  0.22f),
        float2( 0.16f, -0.44f), float2(-0.20f, -0.40f),
        float2( 0.92f,  0.34f), float2(-0.88f,  0.42f),
        float2( 0.38f, -0.90f), float2(-0.44f, -0.86f)
    };
    float visSum = shelterTex.SampleCmpLevelZero(sShelterCmp, sUv, refD) * 1.4f;
    [unroll]
    for (int ti = 0; ti < 8; ++ti)
    {
        const float2 o = kShelterDisk[ti];
        const float2 ro = float2(o.x * cR - o.y * sR, o.x * sR + o.y * cR);
        visSum += shelterTex.SampleCmpLevelZero(sShelterCmp, sUv + ro * radUv, refD);
    }
    float smoothExp = saturate(visSum * (1.0f / 9.4f));
    const float windMagSq = dot(uWeatherWindAndFrontParams.xy, uWeatherWindAndFrontParams.xy);
    if (windMagSq > 4.0f && smoothExp < 0.99f)
    {
        const float refDHigh = clamp((uWeatherShelterBounds.z - (worldPos.z + 1.85f)) * invRange, 0.0f, 0.9995f);
        const float highRoofCover = 1.0f - shelterTex.SampleCmpLevelZero(sShelterCmp, sUv, refDHigh);
        const float windScale = smoothstep(2.0f, 10.0f, sqrt(windMagSq));
        const float2 windDir = uWeatherWindAndFrontParams.xy * rsqrt(windMagSq);
        const float2 upwindShift = -windDir * (0.55f * windScale);
        const float2 slantUv = sUv + float2(upwindShift.x * (1.0f / 64.0f), -upwindShift.y * (1.0f / 64.0f));
        if (highRoofCover > 0.01f && slantUv.x > 0.01f && slantUv.x < 0.99f && slantUv.y > 0.01f && slantUv.y < 0.99f)
        {
            const float slantVis =
                0.50f * shelterTex.SampleCmpLevelZero(sShelterCmp, slantUv, refD) +
                0.25f * shelterTex.SampleCmpLevelZero(sShelterCmp, slantUv + float2( radUv.x * 0.65f, 0.0f), refD) +
                0.25f * shelterTex.SampleCmpLevelZero(sShelterCmp, slantUv + float2(-radUv.x * 0.65f, 0.0f), refD);
            smoothExp = max(smoothExp, slantVis * highRoofCover * windScale * 0.72f);
        }
    }
    const float2 edgeD = min(sUv, 1.0f - sUv);
    const float boxW = saturate(min(edgeD.x, edgeD.y) * 14.0f);
    return lerp(1.0f, smoothExp, boxW);
#else
    return 1.0f;
#endif
}
)") + std::string(R"(
// Weather Phase 5A: 3-Zone Flowing Rain (vertical stick-slip droplets & window streaks,
// steepest-descent slope rivulets, and wind-driven sheet flow + puddle-gradient micro-runoff).
float2 firedodoWeatherEvalVerticalRainLayer(float2 uv, float timeSec, float seed, out float outTrailMask)
{
    const float col = floor(uv.x);
    const float h0 = firedodoWeatherHash21(float2(col + seed, 13.7f));
    const float h1 = firedodoWeatherHash21(float2(col + seed, 47.3f));
    const float h2 = firedodoWeatherHash21(float2(col + seed, 89.1f));

    const float wiggle =
        sin(uv.y * 2.15f + h0 * 6.2831853f) * 0.17f +
        sin(uv.y * 5.20f - h1 * 6.2831853f) * 0.07f;
    const float speed = 0.55f + 0.72f * h1;
    const float t = timeSec * speed + h0 * 11.7f;
    const float slipY = t + sin(t * 2.0f + h2 * 6.2831853f) * 0.30f;
    const float rowY = uv.y + slipY;
    const float cellId = floor(rowY);
    const float activeH = firedodoWeatherHash21(float2(col + seed * 3.1f, cellId));
    const float activeW = smoothstep(0.24f, 0.44f, activeH);
    if (activeW <= 1e-3f)
    {
        outTrailMask = 0.0f;
        return float2(0.0f, 0.0f);
    }

    const float2 gv = float2(frac(uv.x) - 0.5f + wiggle, frac(rowY) - 0.5f);
    const float yOff = -0.34f + 0.62f * (0.5f - 0.5f * cos(frac(t) * 6.2831853f));
    const float dropR = lerp(0.105f, 0.185f, h2);
    const float2 dp = (gv - float2(0.0f, yOff)) * float2(1.0f, 0.56f);
    const float dropDist = length(dp);
    const float dropMask = smoothstep(dropR, dropR * 0.14f, dropDist) * activeW;
    const float2 dropSlope = (dropDist > 1e-4f) ? (dp * (dropMask / max(dropR, 1e-3f))) : float2(0.0f, 0.0f);

    const float aboveDrop = step(yOff, gv.y);
    const float trailH = saturate((gv.y - yOff) * 1.32f);
    const float trailW = lerp(dropR * 0.65f, dropR * 0.14f, trailH);
    const float trailMask = smoothstep(trailW, trailW * 0.14f, abs(gv.x)) * (1.0f - trailH) * aboveDrop * activeW;
    const float microY = frac(gv.y * 6.2f + h1) - 0.5f;
    const float microD = length(float2(gv.x * 1.45f, microY * 0.28f));
    const float microBead = smoothstep(dropR * 0.52f, 0.01f, microD) * trailMask;

    outTrailMask = saturate(max(dropMask, trailMask * 0.85f));
    return dropSlope + float2(gv.x * 2.1f, microY * 0.75f) * (microBead * 0.45f + trailMask * 0.14f);
}

void firedodoWeatherEvalFlowRain3Zone(
    float3 worldPos,
    float3 geomN,
    float camDist,
    float rainRate,
    float surfWet,
    float flowStr,
    float glassStr,
    bool isGlass,
    bool useLinearAlbedo,
    inout float3 ioAlbedo,
    inout float ioRoughness,
    inout float3 ioN,
    inout float ioAlpha,
    inout float ioOutWet)
{
    const float timeSec = uWeatherWaterAndWaveParams.w;
    const float effFlow = saturate(flowStr) * max(rainRate, surfWet * 0.55f);
    const float effGlass = saturate(glassStr) * max(rainRate, surfWet * 0.72f);
    if (effFlow <= 0.01f && (!isGlass || effGlass <= 0.01f))
    {
        return;
    }

    const float absNz = abs(geomN.z);
    if (absNz < 0.62f && camDist < 30.0f)
    {
        const float vertZone = (1.0f - smoothstep(0.34f, 0.62f, absNz)) * saturate(1.0f - camDist * (1.0f / 30.0f));
        const float zoneGain = isGlass ? (vertZone * effGlass) : (vertZone * effFlow);
        if (zoneGain > 0.008f)
        {
            const float wx = abs(geomN.x);
            const float wy = abs(geomN.y);
            const float wSum = max(wx + wy, 1e-4f);
            const float blendX = saturate((wx / wSum - 0.15f) * (1.0f / 0.70f));
            const float horizCoord = lerp(worldPos.x, worldPos.y, blendX);
            const float flowTime = timeSec * (0.78f + 0.88f * rainRate);

            float tMask0 = 0.0f;
            float tMask1 = 0.0f;
            const float2 s0 = firedodoWeatherEvalVerticalRainLayer(
                float2(horizCoord * 3.60f, worldPos.z * 1.15f), flowTime, 1.0f, tMask0);
            const float2 s1 = firedodoWeatherEvalVerticalRainLayer(
                float2(horizCoord * 7.20f + 4.3f, worldPos.z * 2.25f - 1.7f), flowTime * 1.32f, 23.0f, tMask1);

            float2 combSlope = s0 * 0.85f + s1 * 0.52f;
            const float combTrail = saturate(max(tMask0, tMask1 * 0.80f)) * zoneGain;

            float microBead = 0.0f;
            if (isGlass && camDist < 16.0f)
            {
                const float2 mUv = float2(horizCoord * 16.5f, worldPos.z * 16.5f);
                const float2 mCell = floor(mUv);
                const float2 mF = frac(mUv) - 0.5f;
                const float mh0 = firedodoWeatherHash21(mCell + float2(11.3f, 29.7f));
                const float mh1 = firedodoWeatherHash21(mCell + float2(71.1f, 5.9f));
                const float2 mOff = float2(mh0 - 0.5f, mh1 - 0.5f) * 0.46f;
                const float mRad = lerp(0.11f, 0.24f, mh0 * mh1);
                const float2 md = mF - mOff;
                const float mDist = length(md);
                const float mPresent = step(0.42f, mh1) * smoothstep(mRad, mRad * 0.18f, mDist);
                const float wipedClean = 1.0f - saturate(combTrail * 1.8f);
                const float microFade = saturate(1.0f - camDist * (1.0f / 16.0f)) * zoneGain * wipedClean;
                microBead = mPresent * microFade;
                if (mDist > 1e-4f && microBead > 0.01f)
                {
                    combSlope += (md / max(mRad, 1e-3f)) * (microBead * 0.48f);
                }
            }

            const float3 horizRaw = cross(float3(0.0f, 0.0f, 1.0f), geomN);
            const float hLenSq = dot(horizRaw, horizRaw);
            const float3 horizAxis = (hLenSq > 1e-5f) ? (horizRaw * rsqrt(hLenSq)) : float3(1.0f, 0.0f, 0.0f);
            const float3 upAxis = normalize(cross(geomN, horizAxis));
            const float slopeScale = (isGlass ? 0.68f : 0.24f) * zoneGain;

            ioN = normalize(ioN + (horizAxis * combSlope.x + upAxis * combSlope.y) * slopeScale);
            ioRoughness = lerp(ioRoughness, isGlass ? 0.018f : 0.055f, saturate(max(combTrail * 1.25f, microBead)));
            const float dropEdge = saturate(length(combSlope) * 0.85f) * zoneGain;
            ioOutWet = max(ioOutWet, saturate(max(dropEdge * 1.15f, max(combTrail, microBead * 0.72f)) * (isGlass ? 0.98f : 0.78f)));
            if (isGlass)
            {
                const float meniscusRim = saturate(dropEdge * 0.92f + microBead * 0.55f);
                const float bottomGlint = saturate(-combSlope.y * 0.75f) * zoneGain;
                const float3 glassDropTint = useLinearAlbedo
                    ? float3(0.55f, 0.66f, 0.78f)
                    : float3(0.78f, 0.84f, 0.92f);
                ioAlbedo = lerp(ioAlbedo, max(ioAlbedo * 1.15f + glassDropTint * (0.28f + 0.42f * bottomGlint), glassDropTint * 0.32f), saturate(meniscusRim * 0.68f + combTrail * 0.14f));
                ioAlpha = saturate(ioAlpha + dropEdge * 0.40f + microBead * 0.16f + combTrail * 0.10f);
            }
        }
    }

    if (isGlass)
    {
        return;
    }

    const float2x2 rot23 = float2x2(0.9205f, -0.3907f, 0.3907f, 0.9205f);
    const float2x2 rot61 = float2x2(0.4848f, -0.8746f, 0.8746f, 0.4848f);

    if (geomN.z > 0.34f && geomN.z < 0.965f && camDist < 34.0f && effFlow > 0.015f)
    {
        const float slopeZone =
            smoothstep(0.34f, 0.54f, geomN.z) *
            (1.0f - smoothstep(0.84f, 0.965f, geomN.z)) *
            saturate(1.0f - camDist * (1.0f / 34.0f));
        const float2 slopeVec = geomN.xy;
        const float slopeLen = length(slopeVec);
        if (slopeZone > 0.01f && slopeLen > 1e-4f)
        {
            const float2 slopeDir = slopeVec / slopeLen;
            const float slopeSteep = sqrt(saturate(1.0f - geomN.z * geomN.z));
            const float advSpeed = (1.10f + 1.80f * rainRate) * (0.45f + 0.85f * slopeSteep);
            const float p0 = frac(timeSec * 0.58f);
            const float p1 = frac(timeSec * 0.58f + 0.5f);
            const float triBlend = abs(2.0f * p0 - 1.0f);

            const float2 baseP = worldPos.xy * 1.95f;
            const float2 q0 = mul(rot23, baseP - slopeDir * (p0 * advSpeed * 1.55f));
            const float2 q1 = mul(rot23, baseP - slopeDir * (p1 * advSpeed * 1.55f)) + float2(7.3f, -5.1f);
            const float2 r0 = mul(rot61, baseP - slopeDir * (p0 * advSpeed * 1.55f)) * 1.85f;
            const float2 r1 = mul(rot61, baseP - slopeDir * (p1 * advSpeed * 1.55f)) * 1.85f + float2(-4.7f, 9.2f);

            const float h0 = firedodoWeatherNoise2D(q0) * 0.58f + firedodoWeatherNoise2D(r0) * 0.42f;
            const float h1 = firedodoWeatherNoise2D(q1) * 0.58f + firedodoWeatherNoise2D(r1) * 0.42f;
            const float hFlow = lerp(h0, h1, triBlend);

            const float eps = 0.14f;
            const float2 dxQ = mul(rot23, float2(eps, 0.0f));
            const float2 dyQ = mul(rot23, float2(0.0f, eps));
            const float2 dxR = mul(rot61, float2(eps * 1.85f, 0.0f));
            const float2 dyR = mul(rot61, float2(0.0f, eps * 1.85f));
            const float hxP = lerp(firedodoWeatherNoise2D(q0 + dxQ) * 0.58f + firedodoWeatherNoise2D(r0 + dxR) * 0.42f,
                                   firedodoWeatherNoise2D(q1 + dxQ) * 0.58f + firedodoWeatherNoise2D(r1 + dxR) * 0.42f, triBlend);
            const float hxM = lerp(firedodoWeatherNoise2D(q0 - dxQ) * 0.58f + firedodoWeatherNoise2D(r0 - dxR) * 0.42f,
                                   firedodoWeatherNoise2D(q1 - dxQ) * 0.58f + firedodoWeatherNoise2D(r1 - dxR) * 0.42f, triBlend);
            const float hyP = lerp(firedodoWeatherNoise2D(q0 + dyQ) * 0.58f + firedodoWeatherNoise2D(r0 + dyR) * 0.42f,
                                   firedodoWeatherNoise2D(q1 + dyQ) * 0.58f + firedodoWeatherNoise2D(r1 + dyR) * 0.42f, triBlend);
            const float hyM = lerp(firedodoWeatherNoise2D(q0 - dyQ) * 0.58f + firedodoWeatherNoise2D(r0 - dyR) * 0.42f,
                                   firedodoWeatherNoise2D(q1 - dyQ) * 0.58f + firedodoWeatherNoise2D(r1 - dyR) * 0.42f, triBlend);
            const float2 gradF = float2(hxP - hxM, hyP - hyM) * (0.5f / eps);

            const float streamMask = smoothstep(0.42f, 0.78f, hFlow) * slopeZone * effFlow;
            const float2 slopePerturbXY = gradF * (0.052f * slopeZone * effFlow);
            ioN = normalize(ioN + float3(slopePerturbXY.x, slopePerturbXY.y, 0.0f));
            ioRoughness = lerp(ioRoughness, 0.048f, saturate(streamMask * 0.88f));
            ioOutWet = max(ioOutWet, saturate(streamMask * 0.85f));
        }
    }

    if (geomN.z > 0.84f && camDist < 34.0f && effFlow > 0.015f)
    {
        const float flatZone = smoothstep(0.84f, 0.94f, geomN.z) * saturate(1.0f - camDist * (1.0f / 34.0f));
        const float2 windXY = uWeatherWindAndFrontParams.xy;
        const float windSpd = length(windXY);
        const float2 windDir = (windSpd > 0.20f) ? (windXY / windSpd) : float2(0.7071f, 0.7071f);
        const float windFlowW = saturate((windSpd - 0.30f) * 0.22f) * saturate(rainRate * 1.35f);

        float2 runoffDir = float2(0.0f, 0.0f);
        float runoffW = 0.0f;
        if (camDist < 22.0f && surfWet > 0.20f)
        {
            const float pC = firedodoWeatherEvalPuddleNoise(worldPos.xy);
            const float pX = firedodoWeatherEvalPuddleNoise(worldPos.xy + float2(0.35f, 0.0f));
            const float pY = firedodoWeatherEvalPuddleNoise(worldPos.xy + float2(0.0f, 0.35f));
            const float2 pGrad = float2(pX - pC, pY - pC);
            const float gLen = length(pGrad);
            const float rimZone = smoothstep(0.24f, 0.50f, pC) * (1.0f - smoothstep(0.60f, 0.80f, pC));
            if (gLen > 1e-4f && rimZone > 0.01f)
            {
                runoffDir = pGrad / gLen;
                runoffW = rimZone * saturate(gLen * 11.0f) * smoothstep(0.20f, 0.55f, surfWet) * saturate(1.0f - camDist * (1.0f / 22.0f));
            }
        }

        const float combW = max(windFlowW, runoffW) * flatZone * effFlow;
        if (combW > 0.012f)
        {
            const float2 flowVec = windDir * (windFlowW * clamp(windSpd * 0.32f, 0.55f, 2.2f)) + runoffDir * (runoffW * 1.15f);
            const float fp0 = frac(timeSec * 0.52f);
            const float fp1 = frac(timeSec * 0.52f + 0.5f);
            const float fTri = abs(2.0f * fp0 - 1.0f);

            const float2 bp = worldPos.xy * 2.10f;
            const float2 fq0 = mul(rot23, bp - flowVec * fp0);
            const float2 fq1 = mul(rot23, bp - flowVec * fp1) + float2(-6.1f, 8.7f);
            const float2 fr0 = mul(rot61, bp - flowVec * fp0) * 1.92f;
            const float2 fr1 = mul(rot61, bp - flowVec * fp1) * 1.92f + float2(5.3f, -7.4f);

            const float f0 = firedodoWeatherNoise2D(fq0) * 0.55f + firedodoWeatherNoise2D(fr0) * 0.45f;
            const float f1 = firedodoWeatherNoise2D(fq1) * 0.55f + firedodoWeatherNoise2D(fr1) * 0.45f;
            const float fVal = lerp(f0, f1, fTri);

            const float fEps = 0.16f;
            const float2 fdxQ = mul(rot23, float2(fEps, 0.0f));
            const float2 fdyQ = mul(rot23, float2(0.0f, fEps));
            const float2 fdxR = mul(rot61, float2(fEps * 1.92f, 0.0f));
            const float2 fdyR = mul(rot61, float2(0.0f, fEps * 1.92f));
            const float fxP = lerp(firedodoWeatherNoise2D(fq0 + fdxQ) * 0.55f + firedodoWeatherNoise2D(fr0 + fdxR) * 0.45f,
                                   firedodoWeatherNoise2D(fq1 + fdxQ) * 0.55f + firedodoWeatherNoise2D(fr1 + fdxR) * 0.45f, fTri);
            const float fxM = lerp(firedodoWeatherNoise2D(fq0 - fdxQ) * 0.55f + firedodoWeatherNoise2D(fr0 - fdxR) * 0.45f,
                                   firedodoWeatherNoise2D(fq1 - fdxQ) * 0.55f + firedodoWeatherNoise2D(fr1 - fdxR) * 0.45f, fTri);
            const float fyP = lerp(firedodoWeatherNoise2D(fq0 + fdyQ) * 0.55f + firedodoWeatherNoise2D(fr0 + fdyR) * 0.45f,
                                   firedodoWeatherNoise2D(fq1 + fdyQ) * 0.55f + firedodoWeatherNoise2D(fr1 + fdyR) * 0.45f, fTri);
            const float fyM = lerp(firedodoWeatherNoise2D(fq0 - fdyQ) * 0.55f + firedodoWeatherNoise2D(fr0 - fdyR) * 0.45f,
                                   firedodoWeatherNoise2D(fq1 - fdyQ) * 0.55f + firedodoWeatherNoise2D(fr1 - fdyR) * 0.45f, fTri);
            const float2 flowSlope = float2(fxP - fxM, fyP - fyM) * (0.024f * combW / fEps);
            ioN = normalize(ioN + float3(flowSlope.x, flowSlope.y, 0.0f));
            ioRoughness = lerp(ioRoughness, 0.052f, saturate(smoothstep(0.48f, 0.80f, fVal) * combW * 0.72f));
        }
    }
}
)") + std::string(R"(
float3 firedodoWeatherSampleSnowTrail(float2 sampleXY, float surfaceZ)
{
#ifdef FIREDODO_SM66_BINDLESS
    const uint p5Flags = uint(uWeatherFlowRainParams.w + 0.5f);
    if ((p5Flags & 1u) == 0u || uWeatherSnowTrailParams.z <= 1e-6f || uWeatherFlowRainParams.z <= 1e-3f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float2 tUv = (sampleXY - uWeatherSnowTrailParams.xy) * uWeatherSnowTrailParams.z + 0.5f;
    if (tUv.x <= 0.01f || tUv.x >= 0.99f || tUv.y <= 0.01f || tUv.y >= 0.99f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    Texture2D<float4> trailTex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8199u];
    SamplerState sClampUnbiased = SamplerDescriptorHeap[firedodoSamplerBankBase() + 8u];
    float2 texDim;
    trailTex.GetDimensions(texDim.x, texDim.y);
    const float2 pTex = tUv * texDim - 0.5f;
    const float2 fTex = frac(pTex);
    const float2 smoothF = fTex * fTex * fTex * (fTex * (fTex * 6.0f - 15.0f) + 10.0f);
    const float2 smoothUv = (floor(pTex) + smoothF + 0.5f) / max(texDim, float2(1.0f, 1.0f));
    const float4 raw = trailTex.SampleLevel(sClampUnbiased, smoothUv, 0.0f);
    const float sigW = raw.r + raw.g;
    if (sigW <= 1e-4f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float stampWorldZ = (raw.b / sigW) + uWeatherFrontTiming.w;
    const float zMask = 1.0f - smoothstep(0.45f, 0.92f, abs(surfaceZ - stampWorldZ));
    const float2 edgeD = min(tUv, 1.0f - tUv);
    const float boxFade = smoothstep(0.01f, 0.07f, min(edgeD.x, edgeD.y));
    const float w = zMask * boxFade * saturate(uWeatherFlowRainParams.z);
    const float microGrain = (firedodoWeatherNoise2D(sampleXY * 10.5f) - 0.5f) * 0.08f;
    const float cOut = saturate(raw.r + microGrain * smoothstep(0.05f, 0.35f, raw.r) * (1.0f - smoothstep(0.65f, 0.95f, raw.r)));
    const float rOut = saturate(raw.g + microGrain * smoothstep(0.05f, 0.35f, raw.g));
    return float3(cOut * w, rOut * w, saturate(raw.a) * w);
#else
    return float3(0.0f, 0.0f, 0.0f);
#endif
}

float firedodoWeatherEvalSnowHeight(float2 sampleXY, float surfaceZ, out float3 outTrail)
{
    outTrail = firedodoWeatherSampleSnowTrail(sampleXY, surfaceZ);
    const float depthNorm = saturate(uWeatherSnowTrailParams.w * (1.0f / 0.24f));
    const float2x2 rotS = float2x2(0.80f, -0.60f, 0.60f, 0.80f);
    const float driftN =
        0.52f * firedodoWeatherNoise2D(sampleXY * 0.36f + float2(5.1f, -3.7f)) +
        0.32f * firedodoWeatherNoise2D(mul(rotS, sampleXY) * 1.25f + float2(-2.3f, 8.9f)) +
        0.16f * firedodoWeatherNoise2D(sampleXY * 3.10f + float2(11.4f, 2.8f));
    const float basePillow = lerp(lerp(0.88f, 0.56f, depthNorm), lerp(1.00f, 1.18f, depthNorm), driftN);
    return max(0.0f, basePillow * (1.0f - 0.94f * outTrail.x)) + outTrail.y * (0.28f + 0.26f * depthNorm);
}

)") + std::string(firedodo_d3d12_cutover::firedodoGetWeatherDaylightSharedHlsl()) + std::string(firedodo_d3d12_cutover::firedodoGetWeatherSnowSparkleHlsl()) + std::string(firedodo_d3d12_cutover::firedodoGetWeatherThermalSurfaceSharedHlsl()) + std::string(firedodo_d3d12_cutover::firedodoGetWeatherOceanWhitecapSharedHlsl()) + std::string(R"(
void firedodoApplyWeatherSurfacePbr(
    float3 worldPos,
    float3 geomN,
    float3 viewDir,
    float camDist,
    bool isRiggedAvatar,
    bool isExplicitMirror,
    bool isGlassCandidate,
    bool useLinearAlbedo,
    float metallic,
    inout float3 ioAlbedo,
    inout float ioRoughness,
    inout float3 ioN,
    inout float ioAlpha,
    out float outWetFactor,
    uint avatarSkinClass = 0u)
{
    outWetFactor = 0.0f;
    if ((uPunctualAndWaveBCounts.w & 67108864u) == 0u || isExplicitMirror)
    {
        return;
    }
    const uint surfFlags = uint(uWeatherSurfaceParams.w + 0.5f);
    if (isRiggedAvatar && (surfFlags & 4u) == 0u)
    {
        return;
    }
    // Only what faces up can be the roof itself. Everything else lies under it, all the way up to the ceiling.
    const float3 underRoof = worldPos - float3(0.0f, 0.0f, 0.35f * (1.0f - smoothstep(0.0f, 0.35f, geomN.z)));
    float shelterExp = firedodoEvalWeatherShelterExposure(underRoof);
    if (shelterExp < 0.95f && abs(geomN.z) < 0.62f)
    {
        const float2 hDir = geomN.xy;
        const float hLen = length(hDir);
        if (hLen > 1e-3f)
        {
            const float2 outXY = hDir / hLen;
            if (isGlassCandidate)
            {
                const float expOut = firedodoEvalWeatherShelterExposure(underRoof + float3(outXY * 0.85f, 0.0f));
                const float expBack = firedodoEvalWeatherShelterExposure(underRoof - float3(outXY * 0.85f, 0.0f));
                shelterExp = max(shelterExp, max(expOut, expBack) * 0.95f);
            }
            else if (!isRiggedAvatar && abs(geomN.z) < 0.45f)
            {
                const float expWall = firedodoEvalWeatherShelterExposure(underRoof + float3(outXY * 0.65f, 0.0f));
                shelterExp = max(shelterExp, expWall * 0.85f);
            }
        }
    }
    if (shelterExp <= 1e-3f)
    {
        return;
    }
    float frontWake = 1.0f;
    float frontActiveRain = 1.0f;
    if ((surfFlags & 2u) != 0u)
    {
        const float2 d = worldPos.xy - uWeatherFrontGeo.xy;
        const float proj = dot(d, uWeatherFrontGeo.zw);
        const float halfW = max(uWeatherFrontTiming.y, 4.0f);
        const float leadEdge = uWeatherFrontTiming.x + halfW;
        const float behindLead = leadEdge - proj;
        if (behindLead <= 0.0f)
        {
            return;
        }
        const float rampIn = smoothstep(0.0f, max(halfW * 0.75f, 8.0f), behindLead);
        const float trailStart = halfW * 2.0f;
        const float wakeLen = max(uWeatherFrontTiming.z, 90.0f);
        const float dryOut = 1.0f - smoothstep(trailStart, trailStart + wakeLen, behindLead);
        frontWake = rampIn * dryOut;
        const float edgeSoft = max(halfW * 0.35f, 6.0f);
        frontActiveRain = 1.0f - smoothstep(max(halfW - edgeSoft, 0.0f), halfW + edgeSoft, abs(proj - uWeatherFrontTiming.x));
    }

    const uint p5Flags = uint(uWeatherFlowRainParams.w + 0.5f);
    const bool flowRainOn = ((p5Flags & 4u) != 0u) && (uWeatherFlowRainParams.x > 1e-3f);
    const bool glassRainOn = ((p5Flags & 8u) != 0u) && (uWeatherFlowRainParams.y > 1e-3f);
    const bool snowPomOn = ((p5Flags & 2u) != 0u) && (uWeatherSnowTrailParams.w > 0.002f);
    const bool isArchitecturalGlass =
        (abs(geomN.z) < 0.28f && ioRoughness < 0.32f && ioAlpha < 0.90f) ||
        (ioRoughness < 0.14f && ioAlpha < 0.65f);
    const bool isGlassWindow = isGlassCandidate && isArchitecturalGlass && (ioAlpha < 0.96f) && (ioAlpha > 0.02f);

    const uint thermalFlags = uint(uWeatherTempParams.w + 0.5f);
    const float rawFrost = ((thermalFlags & 1u) != 0u) ? (saturate(uWeatherTempParams.y) * shelterExp * frontWake) : 0.0f;
    const float iceFreeze = ((thermalFlags & 4u) != 0u) ? saturate(uWeatherTempParams.z) : 0.0f;
    // What lies under water is as dark as wet ground, but no rain lies on it: there it is the surface of the water that shines.
    const float overWater = smoothstep(-0.12f, 0.02f, worldPos.z - uLocalProbeCountAndParams.w);
    const float soaked = saturate(uWeatherSurfaceParams.x) * shelterExp * frontWake;
    const float rawWet = soaked * overWater;
    const float activeRainRate = saturate(uWeatherSurfaceParams.z) * frontActiveRain * shelterExp * overWater;

    if (isGlassWindow)
    {
        const float liqGlassStr = uWeatherFlowRainParams.y * (1.0f - iceFreeze);
        if (glassRainOn && liqGlassStr > 0.01f && (rawWet > 0.02f || activeRainRate > 0.02f))
        {
            firedodoWeatherEvalFlowRain3Zone(
                worldPos, geomN, camDist, activeRainRate, rawWet,
                0.0f, liqGlassStr, true, useLinearAlbedo,
                ioAlbedo, ioRoughness, ioN, ioAlpha, outWetFactor);
        }
        if ((thermalFlags & 2u) != 0u && uWeatherTempParams.y > 0.02f)
        {
            firedodoWeatherApplyWindowFrost(
                worldPos, geomN, viewDir, camDist, saturate(uWeatherTempParams.y) * shelterExp * frontWake,
                useLinearAlbedo, ioAlbedo, ioRoughness, ioN, ioAlpha);
        }
        return;
    }

    float surfPuddleMask = 0.0f;
    if (soaked > 0.004f)
    {
        if (isRiggedAvatar)
        {
            const float avUpBias = lerp(0.78f, 1.0f, smoothstep(-0.25f, 0.45f, ioN.z)) *
                                   smoothstep(-0.82f, -0.22f, ioN.z);
            const float avWet = rawWet * avUpBias;
            outWetFactor = avWet * 0.90f;
            const float avDarkenTarget = (avatarSkinClass == 1u)
                ? (useLinearAlbedo ? 0.80f : 0.90f)
                : (useLinearAlbedo ? 0.66f : 0.82f);
            ioAlbedo *= lerp(1.0f, avDarkenTarget, soaked * avUpBias * (1.0f - metallic) * saturate(ioRoughness * 1.05f + 0.15f));
            const float avFilm = smoothstep(0.04f, 0.52f, avWet * 0.90f);
            const float avTargetRough = lerp(0.06f, 0.12f, saturate(ioRoughness));
            ioRoughness = lerp(ioRoughness, min(ioRoughness, avTargetRough), saturate(avFilm * 0.96f));
            if (activeRainRate > 0.02f && camDist < 24.0f && abs(ioN.z) < 0.92f)
            {
                const float beadFade = saturate(1.0f - camDist * (1.0f / 24.0f)) * activeRainRate * avFilm;
                const float2 streakCoord = float2((worldPos.x + worldPos.y) * 16.0f, worldPos.z * 6.5f + uWeatherWaterAndWaveParams.w * 2.6f);
                const float2 dropCoord = float2((worldPos.x - worldPos.y) * 34.0f, worldPos.z * 28.0f + uWeatherWaterAndWaveParams.w * 1.4f);
                const float beadN = (firedodoWeatherNoise2D(streakCoord) - 0.5f) * 0.65f +
                                    (firedodoWeatherNoise2D(dropCoord) - 0.5f) * 0.35f;
                const float beadSlope = beadN * beadFade * 0.22f;
                ioN = normalize(ioN + float3(beadSlope, -beadSlope * 0.75f, beadSlope * 0.45f));
            }
        }
        else
        {
            const float upBias = smoothstep(-0.15f, 0.30f, geomN.z) * lerp(0.58f, 1.0f, saturate(geomN.z));
            const float surfWet = rawWet * upBias;
            outWetFactor = surfWet;
            // Wet things throw back about two thirds of the light that they do when dry. 0.82 is that share of an sRGB colour.
            const float porousDark = lerp(1.0f, useLinearAlbedo ? 0.65f : 0.82f, soaked * upBias * (1.0f - metallic) * saturate(ioRoughness * 1.45f));
            ioAlbedo *= porousDark;
            ioRoughness = lerp(ioRoughness, max(0.12f, ioRoughness * 0.30f), surfWet);
            const float flatFilmW = surfWet * smoothstep(0.76f, 0.92f, geomN.z);
            if (flatFilmW > 0.01f)
            {
                ioN = normalize(lerp(ioN, geomN, flatFilmW * 0.42f));
            }

            if (geomN.z > 0.72f && surfWet > 0.15f)
            {
                const float stormExpand = flowRainOn ? (activeRainRate * saturate(uWeatherFlowRainParams.x) * 0.08f) : 0.0f;
                const float puddleN = firedodoWeatherEvalPuddleNoise(worldPos.xy);
                const float puddleMask = smoothstep(0.72f, 0.90f, geomN.z) *
                                         smoothstep(0.56f - surfWet * 0.28f - stormExpand, 0.76f - surfWet * 0.22f - stormExpand * 0.6f, puddleN) *
                                         smoothstep(0.16f, 0.55f, surfWet);
                surfPuddleMask = puddleMask;
                if (puddleMask > 0.01f)
                {
                    ioN = normalize(lerp(ioN, float3(0.0f, 0.0f, 1.0f), smoothstep(0.0f, 0.48f, puddleMask)));
                    ioRoughness = lerp(ioRoughness, 0.045f, puddleMask);
                    firedodoWeatherApplyFrozenPuddle(worldPos, puddleMask, iceFreeze, useLinearAlbedo, ioAlbedo, ioRoughness, ioN);
                }
                if (activeRainRate > 0.02f && camDist < 42.0f && iceFreeze < 0.96f)
                {
                    const float ripDistFade = saturate(1.0f - camDist * (1.0f / 42.0f)) * (1.0f - iceFreeze);
                    const float ripBoost = flowRainOn ? lerp(1.0f, 1.35f, saturate(activeRainRate * uWeatherFlowRainParams.x)) : 1.0f;
                    const float ripWeight = ripDistFade * activeRainRate * ripBoost *
                        max(puddleMask, smoothstep(0.78f, 0.94f, geomN.z) * surfWet * 0.42f);
                    const float2 ripSlope = firedodoWeatherSurfRainRipples(worldPos.xy, uWeatherWaterAndWaveParams.w, ripWeight);
                    ioN = normalize(ioN + float3(ripSlope.x, ripSlope.y, 0.0f));
                }
            }

            if (flowRainOn && iceFreeze < 0.95f)
            {
                firedodoWeatherEvalFlowRain3Zone(
                    worldPos, geomN, camDist, activeRainRate, surfWet,
                    uWeatherFlowRainParams.x * (1.0f - iceFreeze), 0.0f, false, useLinearAlbedo,
                    ioAlbedo, ioRoughness, ioN, ioAlpha, outWetFactor);
            }
        }
    }
)") + std::string(R"(
    const float rawSnow = saturate(uWeatherSurfaceParams.y) * shelterExp * frontWake;
    if (rawSnow > 0.004f)
    {
        const float3 snowCol = useLinearAlbedo ? float3(0.86f, 0.89f, 0.94f) : float3(0.93f, 0.95f, 0.97f);
        if (isRiggedAvatar)
        {
            const float2 avCoord = worldPos.xy * 1.65f + float2(worldPos.z * 1.05f, -worldPos.z * 0.85f);
            const float avSnowN = 0.60f * firedodoWeatherNoise2D(avCoord) +
                                  0.40f * firedodoWeatherNoise2D(avCoord * 2.8f + float2(4.3f, -2.7f));
            float avSkinSuppress = 0.0f;
            if (avatarSkinClass == 1u)
            {
                avSkinSuppress = 0.88f;
            }
            else if (avatarSkinClass == 0u)
            {
                const float3 avLinChk = useLinearAlbedo ? max(ioAlbedo, 0.0f) : firedodoSrgbToLinearRgb(saturate(ioAlbedo));
                const float avLuma = dot(avLinChk, float3(0.2126f, 0.7152f, 0.0722f));
                const float isPeachHue =
                    smoothstep(0.06f, 0.16f, avLinChk.r - avLinChk.b) *
                    smoothstep(0.01f, 0.07f, avLinChk.r - avLinChk.g) *
                    smoothstep(0.01f, 0.08f, avLinChk.g - avLinChk.b) *
                    smoothstep(0.08f, 0.22f, avLuma) *
                    (1.0f - smoothstep(0.58f, 0.82f, avLuma));
                avSkinSuppress = isPeachHue * (1.0f - metallic) * 0.82f;
            }
            const float avAngleThresh = lerp(0.68f, 0.38f, rawSnow);
            const float avSnowMask = smoothstep(-0.08f, 0.26f, (ioN.z - avAngleThresh) + (avSnowN - 0.5f) * 0.24f) *
                                     smoothstep(0.03f, 0.30f, rawSnow);
            const float avSnow = avSnowMask * lerp(0.45f, 0.86f, rawSnow) * (1.0f - avSkinSuppress);
            if (avSnow > 0.004f)
            {
                const float avSparkle = firedodoWeatherSnowSparkle(avCoord * 0.7f, ioN, viewDir, camDist, 0.0f, 0.0f, 0.0f);
                ioAlbedo = lerp(ioAlbedo, snowCol + float3(0.45f, 0.52f, 0.62f) * avSparkle, avSnow);
                ioN = normalize(lerp(ioN, float3(0.0f, 0.0f, 1.0f), avSnow * 0.30f));
                ioRoughness = lerp(ioRoughness, 0.48f, avSnow);
            }
        }
        else
        {
            const float2 gSnowUv = frac((worldPos.xy + uWeatherRegionOriginXY.xy) * (1.0f / 2048.0f));
            const float snowNoise = 0.62f * firedodoWeatherNoise2DPeriodic(gSnowUv * 410.0f + float2(3.7f, -1.9f), 410.0f) +
                                    0.38f * firedodoWeatherNoise2DPeriodic(gSnowUv * 1884.0f + float2(-2.1f, 5.4f), 1884.0f);
            const float shoreNoiseSurf =
                0.58f * firedodoWeatherNoise2DPeriodic(gSnowUv * 860.0f + float2(-8.3f, 4.7f), 860.0f) +
                0.42f * firedodoWeatherNoise2DPeriodic(gSnowUv * 3380.0f + float2(3.1f, -9.2f), 3380.0f);
            const float surfAboveWater = (worldPos.z - uLocalProbeCountAndParams.w) + (shoreNoiseSurf - 0.5f) * 0.28f;
            const float shoreSnowFade = smoothstep(-0.02f, 0.36f, surfAboveWater);
            const float shoreWetBand = (1.0f - smoothstep(-0.04f, 0.42f, surfAboveWater)) *
                                       smoothstep(-0.20f, 0.02f, worldPos.z - uLocalProbeCountAndParams.w) *
                                       smoothstep(0.10f, 0.45f, rawSnow) * smoothstep(0.35f, 0.75f, geomN.z);
            if (shoreWetBand > 0.01f)
            {
                ioAlbedo *= lerp(1.0f, 0.62f, shoreWetBand * (1.0f - metallic));
                ioRoughness = lerp(ioRoughness, min(ioRoughness, 0.24f), shoreWetBand * 0.75f);
                outWetFactor = max(outWetFactor, shoreWetBand * 0.65f);
            }
            const float angleThresh = lerp(0.72f, 0.28f, rawSnow);
            const float powderFactorC = saturate(uWeatherThermalExtraParams.x);
            const float thermalSlushC = (1.0f - powderFactorC) * smoothstep(0.0f, 0.5f, 1.0f - powderFactorC) * 0.55f;
            const float slushMix = saturate(max(rawWet * 1.15f, thermalSlushC)) * smoothstep(0.02f, 0.35f, rawSnow);
            const float snowField = (ioN.z - angleThresh) + (snowNoise - 0.5f) * 0.24f;
            float snowFactor = smoothstep(-0.06f, 0.28f, snowField) *
                               smoothstep(0.02f, 0.35f, rawSnow) * rawSnow * shoreSnowFade;
            snowFactor *= (1.0f - surfPuddleMask * 0.88f);
            if (snowFactor > 0.004f)
            {
                const float depthNorm = saturate(uWeatherSnowTrailParams.w * (1.0f / 0.24f));
                float2 snowEvalXY = worldPos.xy;
                float3 trailData = float3(0.0f, 0.0f, 0.0f);
                float printShadow = 0.0f;
                const float blanketFlatten = lerp(0.25f, 0.96f, saturate(depthNorm * 1.05f));
                float3 snowNormal = lerp(ioN, float3(0.0f, 0.0f, 1.0f), snowFactor * blanketFlatten);

                if (snowPomOn && geomN.z > 0.58f && camDist < 32.0f)
                {
                    const float snowDepthM = uWeatherSnowTrailParams.w * saturate(rawSnow * 1.25f) * lerp(1.0f, 0.42f, slushMix);
                    const float upWeight = smoothstep(0.58f, 0.86f, geomN.z) * smoothstep(0.10f, 0.46f, snowFactor);
                    const float pomDistFade = saturate(1.0f - camDist * (1.0f / 28.0f));
                    const float pomW = upWeight * pomDistFade;

                    if (pomW > 0.02f && snowDepthM > 0.004f)
                    {
                        float2 maxOffXY = -(viewDir.xy / max(viewDir.z, 0.26f)) * (snowDepthM * 2.15f * pomW);
                        const float offLen = length(maxOffXY);
                        if (offLen > 0.48f)
                        {
                            maxOffXY *= (0.48f / offLen);
                        }
                        const int kPomSteps = 12;
                        const float stepLayerH = 1.55f / float(kPomSteps);
                        const float2 stepXY = maxOffXY * (1.0f / float(kPomSteps));
                        float curLayerH = 1.55f;
                        float2 curXY = worldPos.xy;
                        float3 curTrail = float3(0.0f, 0.0f, 0.0f);
                        float curH = firedodoWeatherEvalSnowHeight(curXY, worldPos.z, curTrail);
                        float prevLayerH = curLayerH;
                        float prevH = curH;
                        float2 prevXY = curXY;

                        [unroll]
                        for (int s = 0; s < kPomSteps; ++s)
                        {
                            if (curLayerH <= curH)
                            {
                                break;
                            }
                            prevLayerH = curLayerH;
                            prevH = curH;
                            prevXY = curXY;
                            curLayerH -= stepLayerH;
                            curXY += stepXY;
                            curH = firedodoWeatherEvalSnowHeight(curXY, worldPos.z, curTrail);
                        }
                        const float afterD = curH - curLayerH;
                        const float beforeD = prevLayerH - prevH;
                        const float denom = afterD + beforeD;
                        const float fracT = (denom > 1e-4f) ? saturate(beforeD / denom) : 0.0f;
                        snowEvalXY = lerp(prevXY, curXY, fracT);
                    }

                    const float hCenter = firedodoWeatherEvalSnowHeight(snowEvalXY, worldPos.z, trailData);
                    const float reliefFade = upWeight * saturate(1.0f - camDist * (1.0f / 32.0f));
                    if (reliefFade > 0.01f && (trailData.x > 0.005f || trailData.y > 0.005f || snowDepthM > 0.008f))
                    {
                        const float eps = 0.028f;
                        float3 dummyT;
                        const float hR = firedodoWeatherEvalSnowHeight(snowEvalXY + float2(eps, 0.0f), worldPos.z, dummyT);
                        const float hL = firedodoWeatherEvalSnowHeight(snowEvalXY - float2(eps, 0.0f), worldPos.z, dummyT);
                        const float hU = firedodoWeatherEvalSnowHeight(snowEvalXY + float2(0.0f, eps), worldPos.z, dummyT);
                        const float hD = firedodoWeatherEvalSnowHeight(snowEvalXY - float2(0.0f, eps), worldPos.z, dummyT);
                        const float slopeGain = clamp(snowDepthM * 20.0f, 0.12f, 4.20f) * reliefFade;
                        const float2 gradH = float2(hR - hL, hU - hD) * (slopeGain / (2.0f * eps));
                        snowNormal = normalize(snowNormal + float3(-gradH.x, -gradH.y, 0.0f));

                        if (trailData.x > 0.02f || snowDepthM > 0.045f)
                        {
                            float2 lightDirXY = uPbrSelectedWorldLightAndLightnormY.xy;
                            const float lxyLen = length(lightDirXY);
                            lightDirXY = (lxyLen > 0.08f) ? (lightDirXY / lxyLen) : float2(0.60f, 0.80f);
                            const float shReach = lerp(0.065f, 0.16f, depthNorm);
                            const float hSun1 = firedodoWeatherEvalSnowHeight(snowEvalXY + lightDirXY * shReach, worldPos.z, dummyT);
                            const float hSun2 = firedodoWeatherEvalSnowHeight(snowEvalXY + lightDirXY * (shReach * 2.15f), worldPos.z, dummyT);
                            const float occl = max(hSun1 - hCenter, (hSun2 - hCenter) * 0.88f);
                            printShadow = saturate(occl * (1.20f + depthNorm * 2.40f)) * reliefFade;
                        }
                    }
                }

                const float comp = trailData.x;
                const float rim = trailData.y;
                const float fresh = trailData.z;
                const float3 packedShadowTint = useLinearAlbedo
                    ? float3(0.50f, 0.65f, 0.88f)
                    : float3(0.70f, 0.79f, 0.92f);
                const float shadowMix = saturate(comp * (0.34f + 0.48f * depthNorm) + printShadow * 0.72f);
                float3 effSnowCol = lerp(snowCol, snowCol * packedShadowTint, shadowMix);
                effSnowCol *= (1.0f + rim * (0.05f + 0.10f * depthNorm));
                effSnowCol *= lerp(float3(1.0f, 1.0f, 1.0f), float3(0.78f, 0.82f, 0.88f), slushMix * 0.65f);
                const float thinGroundPeek = comp * saturate(1.0f - uWeatherSnowTrailParams.w * 10.0f) * 0.45f;
                const float depthCoverBoost = lerp(0.84f, 1.22f, saturate(depthNorm * 0.95f));
                const float effSnowCov = saturate(snowFactor * depthCoverBoost * (1.0f - thinGroundPeek));

                const float sparkle = firedodoWeatherSnowSparkle(snowEvalXY, snowNormal, viewDir, camDist, comp, rim, slushMix) * lerp(0.65f, 1.35f, powderFactorC);
                ioAlbedo = lerp(ioAlbedo, effSnowCol + float3(0.55f, 0.62f, 0.72f) * (sparkle * (useLinearAlbedo ? 0.85f : 0.45f)), effSnowCov);
                ioN = normalize(snowNormal);
                const float baseSnowRough = lerp(lerp(0.40f, 0.48f, powderFactorC), 0.22f, comp * (0.55f + 0.45f * fresh));
                const float slushSnowRough = lerp(baseSnowRough, 0.18f, slushMix * 0.78f);
                ioRoughness = lerp(ioRoughness, slushSnowRough, effSnowCov);
            }
        }
    }

    if (!isRiggedAvatar && rawFrost > 0.01f)
    {
        firedodoWeatherApplyHoarfrost(worldPos, viewDir, camDist, rawFrost, rawSnow, useLinearAlbedo, ioAlbedo, ioRoughness, ioN);
    }
}
)") + std::string(firedodo_d3d12_cutover::firedodoGetSkinLightHlsl()) + std::string(firedodo_d3d12_cutover::firedodoGetSkinReliefHlsl()) + std::string(R"(
// What a rigged surface (or unrigged eye attachment) is: 0 = not known, 1 = skin, 2 = not skin, 3 = eye.
uint firedodoGetSkinClass(uint matFlags)
{
#if defined(FIREDODO_SM66_BINDLESS) && !defined(FIREDODO_SNOW_BLANKET_PASS)
    if ((matFlags & 2048u) == 0u && (uPassModeAndFlags & 0xFFu) != 2u)
    {
        const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
        if ((matFlags & 128u) != 0u)
        {
            return (pkt.metaPacked.x >> 3u) & 3u;
        }
        if ((pkt.metaPacked.z & 268435456u) != 0u)
        {
            return (((pkt.metaPacked.x >> 3u) & 3u) == 3u) ? 3u : 0u;
        }
    }
#endif
    return 0u;
}

// Bit 5 of metaPacked.x on Eye draws marks that the avatar already wears a creator-made glossy cornea overlay.
bool firedodoEyeHasExternalCornea(uint matFlags)
{
#if defined(FIREDODO_SM66_BINDLESS) && !defined(FIREDODO_SNOW_BLANKET_PASS)
    if ((matFlags & 2048u) == 0u && (uPassModeAndFlags & 0xFFu) != 2u)
    {
        const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
        if (((matFlags & 128u) != 0u) || ((pkt.metaPacked.z & 268435456u) != 0u))
        {
            return (((pkt.metaPacked.x >> 3u) & 3u) == 3u) && ((pkt.metaPacked.x & 32u) != 0u);
        }
    }
#endif
    return false;
}

// Client-side HairClass packed in metaPacked.x bits 5..6: 0 = None, 1 = HairCard, 2 = HairSolid.
// When bit 7 (128u = FurShell) is set or SkinClass == Eye (3u), this returns 0u.
uint firedodoGetHairClass(uint matFlags)
{
#if defined(FIREDODO_SM66_BINDLESS) && !defined(FIREDODO_SNOW_BLANKET_PASS)
    if ((matFlags & 2048u) == 0u && (uPassModeAndFlags & 0xFFu) != 2u)
    {
        const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
        if ((pkt.metaPacked.x & 128u) != 0u)
        {
            return 0u;
        }
        if (((pkt.metaPacked.x >> 3u) & 3u) == 3u)
        {
            return 0u;
        }
        if (((matFlags & 128u) != 0u) || ((pkt.metaPacked.z & 268435456u) != 0u))
        {
            return (pkt.metaPacked.x >> 5u) & 3u;
        }
    }
#endif
    return 0u;
}

#ifdef FIREDODO_FUR_SHELL_PASS
// Client-side FurShell flag (metaPacked.x bit 7) & 2-bit tier (bits 5..6) on non-terrain draws.
bool firedodoIsFurShell(uint matFlags)
{
#if defined(FIREDODO_SM66_BINDLESS) && !defined(FIREDODO_SNOW_BLANKET_PASS)
    if ((matFlags & 2048u) == 0u && (uPassModeAndFlags & 0xFFu) != 2u)
    {
        return (gDrawPackets[gFiredodoActiveDrawPacketIndex].metaPacked.x & 128u) != 0u;
    }
#endif
    return false;
}

uint firedodoGetFurShellTier(uint matFlags)
{
#if defined(FIREDODO_SM66_BINDLESS) && !defined(FIREDODO_SNOW_BLANKET_PASS)
    if ((matFlags & 2048u) == 0u && (uPassModeAndFlags & 0xFFu) != 2u)
    {
        return (gDrawPackets[gFiredodoActiveDrawPacketIndex].metaPacked.x >> 5u) & 3u;
    }
#endif
    return 0u;
}
)") + std::string(R"(
// Fas 2: Physical Fur & Fluffy Fabric shading, procedural microfibers, and flat 2-step inter-shell micro-parallax.
// Compiled exclusively inside FIREDODO_FUR_SHELL_PASS so standard scene PSOs pay zero DXIL/VGPR/compile overhead.
float firedodoFurShellTierThicknessM(uint tier)
{
    if (tier == 0u) return 0.0018f;
    if (tier == 1u) return 0.0040f;
    if (tier == 2u) return 0.0085f;
    return 0.0160f;
}

float firedodoFurShellTierCellM(uint tier)
{
    if (tier == 0u) return 0.0011f;
    if (tier == 1u) return 0.0016f;
    if (tier == 2u) return 0.0022f;
    return 0.0030f;
}

float3 firedodoFurHash23(int2 c)
{
    uint h0 = (uint(c.x) * 0x8DA6B343u) ^ (uint(c.y) * 0xD8163841u);
    h0 = (h0 ^ (h0 >> 13u)) * 0x5BD1E995u;
    h0 ^= (h0 >> 15u);
    uint h1 = h0 * 0x27D4EB2Du + 0x165667B1u;
    h1 ^= (h1 >> 15u);
    uint h2 = h1 * 0x85EBCA6Bu + 0xC2B2AE35u;
    h2 ^= (h2 >> 13u);
    return float3(
        float(h0 & 0xFFFFu) * (1.0f / 65536.0f),
        float(h1 & 0xFFFFu) * (1.0f / 65536.0f),
        float(h2 & 0xFFFFu) * (1.0f / 65536.0f));
}

// Flat unrolled 2x2 nearest jittered Voronoi tapered hair/wool strand field (zero dynamic loop back-edges).
float firedodoEvalFurFiberOctave(float2 p, float h, float2 bendShift, out float2 outSlope)
{
    outSlope = float2(0.0f, 0.0f);
    const float2 warped = p - bendShift * (h * h);
    const float2 baseCell = floor(warped);
    const float2 fracP = warped - baseCell;
    const int2 stepDir = int2((fracP.x < 0.5f) ? -1 : 1, (fracP.y < 0.5f) ? -1 : 1);
    const int2 iBase = int2(baseCell);

    float bestCov = 0.0f;
    float2 bestDelta = float2(0.0f, 0.0f);
    [unroll]
    for (int cy = 0; cy <= 1; ++cy)
    {
        [unroll]
        for (int cx = 0; cx <= 1; ++cx)
        {
            const int2 cell = iBase + int2(cx * stepDir.x, cy * stepDir.y);
            const float3 rnd = firedodoFurHash23(cell);
            const float strandLen = lerp(0.58f, 1.00f, rnd.z);
            if (h <= strandLen + 0.08f)
            {
                const float relH = saturate(h / max(strandLen, 0.10f));
                const float2 curl = (float2(rnd.x, rnd.y) - 0.5f) * (0.28f * h * h);
                const float2 center = float2(cell) + lerp(0.18f, 0.82f, rnd.xy) + curl;
                const float2 d = warped - center;
                const float dist = length(d);
                const float radius = lerp(0.56f, 0.24f, pow(relH, 0.78f));
                const float tipFade = 1.0f - smoothstep(strandLen - 0.06f, strandLen + 0.06f, h);
                const float cov = (1.0f - smoothstep(radius * 0.48f, radius, dist)) * tipFade;
                if (cov > bestCov)
                {
                    bestCov = cov;
                    bestDelta = d / max(radius, 0.08f);
                }
            }
        }
    }
    outSlope = bestDelta * bestCov;
    return bestCov;
}

float firedodoEvalFurRootAo(float h, float strength)
{
    const float rawAo = lerp(0.34f, 1.0f, pow(saturate(h), 0.72f));
    return lerp(1.0f, rawAo, saturate(strength));
}

float3 firedodoApplyFurMultipleScatterTint(float3 linAlb, float h, float strength)
{
    const float rootW = (1.0f - saturate(h)) * saturate(strength) * 0.42f;
    const float3 safeAlb = max(linAlb, 0.0f);
    const float luma = dot(safeAlb, float3(0.2126f, 0.7152f, 0.0722f));
    const float3 ratio = clamp(safeAlb / max(luma, 0.02f), 0.04f, 4.0f);
    const float3 satAlb = safeAlb * pow(ratio, 0.32f);
    return lerp(safeAlb, min(satAlb, safeAlb * 1.35f), rootW);
}

float3 firedodoFurSheenTint(float3 linAlb)
{
    const float3 safeAlb = max(linAlb, 0.0f);
    const float albLuma = dot(safeAlb, float3(0.2126f, 0.7152f, 0.0722f));
    const float darkGuard = lerp(0.28f, 1.0f, smoothstep(0.01f, 0.18f, albLuma));
    const float3 brightFib = saturate(pow(max(safeAlb, 0.004f), 0.48f) * 1.12f);
    return lerp(float3(0.95f, 0.94f, 0.92f), brightFib, 0.58f) * darkGuard;
}

// Charlie / Velvet Microfiber Sheen (glTF KHR_materials_sheen, Estevez & Kulla 2017) weighted to outer fiber tips.
float3 firedodoEvalFurCharlieSheen(
    float3 N,
    float3 V,
    float3 L,
    float3 linAlb,
    float h,
    float sheenRough,
    float strength)
{
    if (strength <= 1e-4f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float tipWeight = smoothstep(0.18f, 1.0f, saturate(h));
    if (tipWeight <= 1e-4f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float NdotV = max(abs(dot(N, V)), 0.02f);
    const float NdotL = dot(N, L);
    const float wrapNdl = saturate((NdotL + 0.25f) / 1.25f);
    const float r = clamp(sheenRough, 0.25f, 0.95f);
    const float invR = 1.0f / (r * r);
    float charlie = 0.0f;
    const float3 hSum = L + V;
    const float hLenSq = dot(hSum, hSum);
    if (hLenSq > 1e-5f && wrapNdl > 1e-4f)
    {
        const float3 H = hSum * rsqrt(hLenSq);
        const float NdotH = saturate(abs(dot(N, H)));
        const float sin2H = max(1.0f - NdotH * NdotH, 1e-4f);
        const float D = (2.0f + invR) * pow(sin2H, 0.5f * invR) * (1.0f / 6.2831853f);
        const float nlVis = max(NdotL, 0.08f);
        const float Vis = 0.25f / max(nlVis + NdotV - nlVis * NdotV, 0.06f);
        charlie = D * Vis * wrapNdl;
    }
    const float grazing = pow(1.0f - NdotV, 2.0f);
    const float backDot = saturate(dot(V, -L));
    const float backRim = pow(backDot, 3.2f) * grazing * smoothstep(-0.30f, 0.35f, NdotL) * 0.72f;
    const float energy = min((charlie * 0.54f + backRim * 0.92f) * tipWeight * clamp(strength, 0.0f, 2.0f), 0.95f);
    return firedodoFurSheenTint(linAlb) * energy;
}

float3 firedodoEvalFurSheenIbl(
    float3 N,
    float3 V,
    float3 linAlb,
    float h,
    float3 ambIrradiance,
    float aoFactor,
    float strength)
{
    if (strength <= 1e-4f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float tipWeight = smoothstep(0.18f, 1.0f, saturate(h));
    const float NdotV = max(abs(dot(N, V)), 0.02f);
    const float grazing = pow(1.0f - NdotV, 2.6f);
    const float e = min(grazing * tipWeight * 0.34f * clamp(strength, 0.0f, 2.0f), 0.55f);
    return firedodoFurSheenTint(linAlb) * max(ambIrradiance, 0.0f) * (e * aoFactor);
}

float3 firedodoEvalFurSleekCoatLobe(
    float3 N,
    float3 V,
    float3 L,
    float3 linAlb,
    float h,
    float sleekHint,
    float strength)
{
    if (strength <= 1e-4f || sleekHint <= 1e-3f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float NdotL = dot(N, L);
    const float wrap = smoothstep(-0.12f, 0.45f, NdotL);
    if (wrap <= 1e-4f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float3 hSum = L + V;
    const float hLenSq = dot(hSum, hSum);
    if (hLenSq <= 1e-6f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float3 H = hSum * rsqrt(hLenSq);
    const float NdotH = saturate(dot(N, H));
    const float lobe = pow(NdotH, 22.0f) * wrap * smoothstep(0.15f, 0.90f, saturate(h));
    const float gain = min(lobe * sleekHint * 0.20f * clamp(strength, 0.0f, 2.0f), 0.22f);
    return firedodoFurSheenTint(linAlb) * gain;
}
)") + std::string(R"(
#ifdef FIREDODO_SM66_BINDLESS
// Reconstruct perpendicular shell height h in [0..1] above opaque solid core using SRV 8227u.
float firedodoComputeFurShellHeight(
    float2 svPosXy,
    float3 fragWorldCamRel,
    float3 geomN,
    float tierThicknessM,
    float authoredAlpha,
    out float outIsSilhouette)
{
    outIsSilhouette = 0.0f;
    // Continuous density-derived height fallback for sky silhouettes, no-opaque-core garments
    // (e.g. single-face all-alpha sweaters over BoM body alpha cuts), and AlphaMask passes:
    // solid ribbed collars / dense base layers (alpha -> 1) stay near root (0.18), sparse tips -> 1.0.
    const float fallbackH = lerp(0.18f, 1.0f, 1.0f - smoothstep(0.12f, 0.96f, saturate(authoredAlpha)));
    if (((uPassModeAndFlags & 262144u) != 0u) ||
        ((uPassModeAndFlags & 0xFFu) < 4u) ||
        (((uEepCelestialAndWaterFlags.w & 16u) == 0u) && ((uPunctualAndWaveBCounts.w & 2048u) == 0u)))
    {
        outIsSilhouette = 0.5f;
        return fallbackH;
    }
    Texture2D<float> opaqueDepthTex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8227u];
    uint dw = 0u, dh = 0u;
    opaqueDepthTex.GetDimensions(dw, dh);
    if (dw == 0u || dh == 0u)
    {
        outIsSilhouette = 0.5f;
        return fallbackH;
    }
    const int2 px = clamp(int2(svPosXy), int2(0, 0), int2(int(dw) - 1, int(dh) - 1));
    const float rawD = opaqueDepthTex.Load(int3(px, 0));
    const bool revZ = isMainReverseZActive();
    if (revZ ? (rawD <= 1e-6f) : (rawD >= 0.999999f))
    {
        outIsSilhouette = 1.0f;
        return fallbackH;
    }
    const float2 uv = (float2(px) + 0.5f) / float2(float(dw), float(dh));
    const float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    const float4 hClip = mul(uMainInvViewProj, float4(ndc, rawD, 1.0f));
    if (!isfinite(hClip.w) || abs(hClip.w) <= 1e-7f)
    {
        outIsSilhouette = 0.5f;
        return fallbackH;
    }
    const float3 opaquePosCamRel = hClip.xyz / hClip.w;
    const float fragDist = length(fragWorldCamRel);
    const float opaqueDist = length(opaquePosCamRel);
    const float depthDelta = opaqueDist - fragDist;
    if (depthDelta <= 0.0f)
    {
        return 0.0f;
    }
    const float normalLift = max(dot(fragWorldCamRel - opaquePosCamRel, geomN), 0.0f);
    const float effLift = max(normalLift, depthDelta * 0.35f);
    const float nearH = saturate(effLift / max(tierThicknessM, 0.0008f));
    const float maxCoreDist = max(tierThicknessM * 4.0f, 0.014f);
    if (depthDelta > maxCoreDist)
    {
        outIsSilhouette = smoothstep(maxCoreDist, maxCoreDist * 2.0f, depthDelta);
        return lerp(nearH, fallbackH, outIsSilhouette);
    }
    return nearH;
}

// Procedural tapered microfibers + close-range (< 6..8 m) 5-step inter-shell micro-parallax raymarching.
void firedodoEvaluateFurMicrofibersAndParallax(
    float2 svPosXy,
    float2 baseUv,
    float2 dUvDx,
    float2 dUvDy,
    float3 dPdx,
    float3 dPdy,
    float3 geomN,
    float3 V,
    float camDist,
    float tierThicknessM,
    float fiberCellM,
    float strength,
    float authoredAlpha,
    float vertFactorAlpha,
    bool canSculptAlpha,
    inout float ioHeightH,
    inout float ioOutAlpha,
    out float3 outMidTexRgb,
    out float outMidTexBlend,
    out float3 outNormalOffset)
{
    outMidTexRgb = float3(1.0f, 1.0f, 1.0f);
    outMidTexBlend = 0.0f;
    outNormalOffset = float3(0.0f, 0.0f, 0.0f);
    const float3 faceVec = cross(dPdx, dPdy);
    const float faceArea = length(faceVec);
    const float uvDetSigned = dUvDx.x * dUvDy.y - dUvDx.y * dUvDy.x;
    const float uvArea = abs(uvDetSigned);
    if (!(faceArea > 1e-16f) || !(uvArea > 1e-20f))
    {
        return;
    }
    const float metresPerUv = sqrt(faceArea / uvArea);
    const float level = log2(clamp(metresPerUv / max(fiberCellM, 0.0005f), 16.0f, 4096.0f));
    const float coarseLevel = floor(level);
    const float cells0 = exp2(coarseLevel);
    const float uvStepPx = sqrt(max(dot(dUvDx, dUvDx), dot(dUvDy, dUvDy)));
    const float cellPx0 = 1.0f / max(cells0 * uvStepPx, 1e-7f);
    const float fiberLodW = smoothstep(2.0f, 5.2f, cellPx0);
    if (fiberLodW <= 1e-4f)
    {
        return;
    }

    // Exact dual screen-derivative tangent projection: world vector W -> UV shift dUv(W).
    const float3 r1 = cross(dPdy, geomN);
    const float3 r2 = cross(geomN, dPdx);
    const float det = dot(dPdx, r1);
    float2 uvShiftPerM = float2(0.0f, 0.0f);
    float2 gravBendUv = float2(0.0f, 0.14f);
    if (abs(det) > 1e-14f && isfinite(det))
    {
        const float invDet = 1.0f / det;
        const float nDotV = max(abs(dot(geomN, V)), 0.30f);
        float3 viewTan = (-V + geomN * dot(V, geomN)) / nDotV;
        const float vtLen = length(viewTan);
        if (vtLen > 2.2f)
        {
            viewTan *= (2.2f / vtLen);
        }
        uvShiftPerM = dUvDx * (dot(viewTan, r1) * invDet) + dUvDy * (dot(viewTan, r2) * invDet);
        // Subtle gravity droop (-Z world) projected into fiber cell space.
        const float3 gravTan = float3(0.0f, 0.0f, -1.0f) - geomN * (-geomN.z);
        const float2 gravUvPerM = dUvDx * (dot(gravTan, r1) * invDet) + dUvDy * (dot(gravTan, r2) * invDet);
        const float2 gravCell = gravUvPerM * (cells0 * min(tierThicknessM, 0.012f));
        const float gcLen = length(gravCell);
        gravBendUv = (gcLen > 0.35f) ? (gravCell * (0.35f / gcLen)) : gravCell;
    }

    const float shift0 = 13.7f * coarseLevel;

    // Preserve solid ribbed collars, cuffs, and solid base knit (authoredAlpha -> 1.0) untouched
    // while applying full procedural microfiber sculpting inside semi-transparent fluff zones.
    const float fluffSculptMask = 1.0f - smoothstep(0.86f, 0.98f, authoredAlpha);
    const float fiberBlend = fiberLodW * saturate(strength) * fluffSculptMask;
    const float rayDistW = (canSculptAlpha && fiberBlend > 1e-4f) ? (1.0f - smoothstep(4.0f, 6.5f, camDist)) : 0.0f;
    const bool doRay = (rayDistW > 0.01f);
    const float sliceDepthM = tierThicknessM * 0.28f;
    float midAlpha = authoredAlpha;
    if (doRay && dot(uvShiftPerM, uvShiftPerM) > 1e-12f)
    {
        const float2 midUv = baseUv + uvShiftPerM * (0.45f * sliceDepthM * rayDistW);
        const float4 midSample = firedodoSampleAlbedoGrad(midUv, dUvDx, dUvDy);
        midAlpha = saturate(midSample.a * vertFactorAlpha);
        outMidTexRgb = midSample.rgb;
    }

    // Flat zero-loop microfiber + 2-step close-range micro-parallax (max 12 Voronoi cells total).
    // Eliminates nested dynamic loops that caused NVIDIA PTX register-allocator blowup.
    float2 singleSlope = float2(0.0f, 0.0f);
    const float baseFib = firedodoEvalFurFiberOctave(baseUv * cells0 + shift0, ioHeightH, gravBendUv, singleSlope);
    const float singleTaper = lerp(0.88f, 0.42f, pow(ioHeightH, 0.85f));
    const float singleSculptedAlpha = saturate(authoredAlpha * lerp(singleTaper, 1.38f, baseFib));
    float2 accumSlope = singleSlope;

    if (canSculptAlpha && fiberBlend > 1e-4f)
    {
        if (doRay)
        {
            const float ign = frac(52.9829189f * frac(dot(floor(svPosXy), float2(0.06711056f, 0.00583715f))));
            const float stepLayerAlphaBase = max(authoredAlpha, midAlpha * 0.82f);
            float accumCov = 0.0f;
            float accumHeightSum = 0.0f;
            float accumWeightSum = 0.0f;
            float2 raySlope = float2(0.0f, 0.0f);

            const float t0 = saturate(0.28f + (ign - 0.5f) * 0.22f);
            const float h0 = saturate(ioHeightH - t0 * 0.26f * rayDistW);
            float2 sl0 = float2(0.0f, 0.0f);
            const float f0 = firedodoEvalFurFiberOctave((baseUv + uvShiftPerM * (t0 * sliceDepthM * rayDistW)) * cells0 + shift0, h0, gravBendUv, sl0);
            const float m0 = lerp(authoredAlpha, stepLayerAlphaBase, smoothstep(0.15f, 0.75f, t0));
            const float d0 = saturate(m0 * lerp(lerp(0.86f, 0.36f, pow(h0, 0.85f)), 1.42f, f0)) * 0.68f;
            accumCov = d0;
            accumHeightSum = d0 * h0;
            accumWeightSum = d0;
            raySlope = sl0 * d0;

            const float t1 = saturate(0.72f + (ign - 0.5f) * 0.22f);
            const float h1 = saturate(ioHeightH - t1 * 0.26f * rayDistW);
            float2 sl1 = float2(0.0f, 0.0f);
            const float f1 = firedodoEvalFurFiberOctave((baseUv + uvShiftPerM * (t1 * sliceDepthM * rayDistW)) * cells0 + shift0, h1, gravBendUv, sl1);
            const float m1 = lerp(authoredAlpha, stepLayerAlphaBase, smoothstep(0.15f, 0.75f, t1));
            const float d1 = saturate(m1 * lerp(lerp(0.86f, 0.36f, pow(h1, 0.85f)), 1.42f, f1)) * 0.68f;
            const float c1 = (1.0f - accumCov) * d1;
            accumCov += c1;
            accumHeightSum += c1 * h1;
            accumWeightSum += c1;
            raySlope += sl1 * c1;

            const float sculptedRayAlpha = saturate(lerp(authoredAlpha, max(accumCov, authoredAlpha * 0.48f), 0.85f));
            const float blendedSculptAlpha = lerp(singleSculptedAlpha, sculptedRayAlpha, rayDistW);
            const float alphaGate = smoothstep(0.02f, 0.14f, authoredAlpha + midAlpha * 0.5f * rayDistW);
            ioOutAlpha = lerp(ioOutAlpha, blendedSculptAlpha, fiberBlend * 0.80f * alphaGate);
            accumSlope = lerp(singleSlope, raySlope, rayDistW);
            if (accumWeightSum > 1e-4f)
            {
                const float rayEffH = accumHeightSum / accumWeightSum;
                const float rayEffBlend = fiberBlend * rayDistW * alphaGate;
                ioHeightH = lerp(ioHeightH, rayEffH, rayEffBlend * 0.65f);
                outMidTexBlend = rayEffBlend * 0.32f * smoothstep(0.08f, 0.45f, midAlpha);
            }
        }
        else
        {
            const float alphaGate = smoothstep(0.02f, 0.14f, authoredAlpha);
            ioOutAlpha = lerp(ioOutAlpha, singleSculptedAlpha, fiberBlend * 0.80f * alphaGate);
        }
    }

    // Subtle micro-strand tangent normal ripple so close-up yarn/fur catches directional highlights.
    // Preserve uvDetSigned orientation so mirrored UV islands never flip micro-strand shading inside-out.
    const float slopeLenSq = dot(accumSlope, accumSlope);
    if (slopeLenSq > 1e-6f && abs(det) > 1e-14f)
    {
        const float3 tDirRaw = dPdx * dUvDy.y - dPdy * dUvDx.y;
        const float3 bDirRaw = dPdy * dUvDx.x - dPdx * dUvDy.x;
        const float tLenSq = dot(tDirRaw, tDirRaw);
        const float bLenSq = dot(bDirRaw, bDirRaw);
        if (tLenSq > 1e-14f && bLenSq > 1e-14f)
        {
            const float uvSign = (uvDetSigned < 0.0f) ? -1.0f : 1.0f;
            const float3 tU = tDirRaw * (rsqrt(tLenSq) * uvSign);
            const float3 tV = bDirRaw * (rsqrt(bLenSq) * uvSign);
            outNormalOffset = (tU * accumSlope.x + tV * accumSlope.y) * (0.22f * fiberLodW * saturate(strength));
        }
    }
}
#endif
#endif // FIREDODO_FUR_SHELL_PASS

float3 firedodoEvalSubsurfaceScattering(
    float3 diffuseLin,
    float3 N,
    float3 V,
    float3 L,
    float3 sunlitLin,
    float shadowVis,
    float metallic,
    float roughness,
    bool isFoliageCardHint,
    bool isAvatarOrRigged,
    uint skinClass,
    float skinCurvature = 0.42f)
{
    if ((uPunctualAndWaveBCounts.w & 2097152u) == 0u)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float skinIntensity = clamp(uWaveDVisualParams.y, 0.0f, 3.0f);
    const float foliageIntensity = clamp(uWaveDVisualParams.z, 0.0f, 3.0f);
    if (skinIntensity <= 1e-3f && foliageIntensity <= 1e-3f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float nonMetal = saturate(1.0f - metallic * 4.0f);
    if (nonMetal <= 0.01f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float litShadow = saturate(shadowVis);
    if (litShadow <= 1e-3f && !isAvatarOrRigged)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }

    // Skin goes by what the surface is, and by its colour when that is not known. Foliage goes strictly by
    // real foliage cutout/card flags (green, autumn and blossom leaves, but no green walls).
    float skinWeight = isAvatarOrRigged
        ? firedodoSkinScatterWeight(skinClass, diffuseLin, roughness, nonMetal)
        : 0.0f;

    const float foliageWeight = (!isAvatarOrRigged && isFoliageCardHint) ? nonMetal : 0.0f;
    skinWeight = saturate(skinWeight - foliageWeight * 2.0f);
    if (skinWeight <= 0.01f && foliageWeight <= 0.01f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }

    float3 sssOut = float3(0.0f, 0.0f, 0.0f);
    if (skinWeight > 0.01f && skinIntensity > 1e-3f)
    {
        const float3 baseScatter = firedodoSkinScatterTerm(N, V, L);
        const float3 curvedTerminator = firedodoSkinTerminatorScatter(N, L, skinCurvature);
        const float3 neutralTerminator = firedodoSkinTerminatorScatter(N, L, 0.4242f);
        sssOut += max(baseScatter + (curvedTerminator - neutralTerminator), 0.0f) *
            diffuseLin * sunlitLin * (litShadow * skinWeight * skinIntensity);
    }

    if (foliageWeight > 0.01f && foliageIntensity > 1e-3f)
    {
        sssOut += firedodoLeafScatterTerm(N, V, L) * diffuseLin * sunlitLin * (litShadow * foliageWeight * foliageIntensity);
    }

    return min(max(sssOut, float3(0.0f, 0.0f, 0.0f)), float3(4.0f, 4.0f, 4.0f));
}

float3 firedodoPerturbParticleSphereNormal(float2 baseUv, float3 V, float3 fallbackN)
{
    const float2 pUv = frac(baseUv) - 0.5f;
    const float pDist2 = dot(pUv, pUv);
    if (pDist2 < 0.25f)
    {
        const float pZ = sqrt(max(0.0f, 0.25f - pDist2)) * 2.0f;
        const float3 bbFwd = V;
        const float3 refUp = (abs(bbFwd.z) < 0.99f) ? float3(0.0f, 0.0f, 1.0f) : float3(1.0f, 0.0f, 0.0f);
        const float3 bbRight = normalize(cross(refUp, bbFwd));
        const float3 bbUp = cross(bbFwd, bbRight);
        return normalize(bbRight * (pUv.x * 2.0f) + bbUp * (-pUv.y * 2.0f) + bbFwd * pZ);
    }
    return fallbackN;
}

float3 firedodoEvalLitParticleSurface(
    float3 diffuseLin,
    float3 sphereN,
    float3 V,
    float3 L,
    float3 ambLin,
    float3 sunlitLin,
    float shadowVis)
{
    const float NdotL = dot(sphereN, L);
    const float halfLambert = saturate((NdotL + 0.35f) / 1.35f);
    const float forwardDot = saturate(dot(-V, L));
    const float mieHalo = pow(forwardDot, 3.5f) * 0.40f;
    const float3 incoming = ambLin + (halfLambert + mieHalo) * shadowVis * sunlitLin;
    return max(float3(0.0f, 0.0f, 0.0f), incoming * diffuseLin);
}
)") + std::string(R"(
// Paket 3: Stock Second Life OpenGL Blinn-Phong direct specular (softenLightF.glsl:961-980 + pipeline.cpp:2231-2239 mLightFunc)
float3 firedodoEvalLegacyBlinnSpec(
    float3 N,
    float3 V,
    float3 L,
    float legacyGloss,
    float shadowVis,
    float3 sunSpecCol,
    float3 bpSpecTint)
{
    if (legacyGloss <= 1e-4f || shadowVis <= 1e-4f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float nl = dot(N, L);
    if (nl <= 1e-4f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float3 H = normalize(L + V);
    const float nh = saturate(dot(N, H));
    if (nh <= 1e-4f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float nv = max(abs(dot(N, V)), 1e-3f);
    const float vh = max(dot(V, H), 1e-3f);
    const float litGate = min(nl * 6.0f, 1.0f);
    const float fres = pow(1.0f - vh, 5.0f) * 0.4f + 0.5f;
    const float gt = max(0.0f, min((2.0f * nh * nv) / vh, (2.0f * nh * nl) / vh));
    const float n = legacyGloss * legacyGloss * 368.0f;
    const float lf = pow(nh, n) * ((n + 2.0f) * (n + 4.0f)) / (8.0f * 3.14159265f * (exp2(-n * 0.5f) + n));
    const float specFactor = min(litGate * shadowVis * fres * lf * (gt / max(nh * nl, 1e-4f)), 64.0f);
    return max(0.0f, specFactor * sunSpecCol * bpSpecTint);
}

// Paket 3: Stock SL applyGlossEnv + DIFFUSE_ALPHA_MODE_EMISSIVE mix + applyLegacyEnv + cornea glare alpha lift
void firedodoApplyLegacyGlossAndEnv(
    inout float3 lit,
    float3 albedo,
    float3 bpSpec,
    float3 iblRadiance,
    float3 legacyEnvRad,
    float3 bpSpecTint,
    float legacyGloss,
    float envMask,
    float envFromRain,
    float legacyEmissiveMask,
    float NdotV,
    float bpSpecAo,
    float bpMirrorBoost,
    float bpEnvGain,
    float envShadowAtten,
    float3 emissiveTexRgb,
    bool allowAlphaGlare,
    float vertexAlpha,
    inout float outAlpha)
{
    lit = max(0.0f, lit + bpSpec);
    float3 bpGlossEnv = float3(0.0f, 0.0f, 0.0f);
    if (legacyGloss > 1e-4f)
    {
        float3 gEnv = min(iblRadiance, float3(10.0f, 10.0f, 10.0f)) * 0.5f;
        float gFres = clamp(1.0f - NdotV, 0.3f, 1.0f);
        gFres = gFres * gFres * legacyGloss;
        gEnv *= bpSpecTint * gFres * bpSpecAo * envShadowAtten;
        gEnv *= saturate(1.0f - lit);
        bpGlossEnv = max(0.0f, gEnv * 0.5f);
        lit += bpGlossEnv;
    }
    if (legacyEmissiveMask > 1e-4f)
    {
        lit = lerp(lit, albedo, saturate(legacyEmissiveMask));
    }
    if (bpMirrorBoost > 0.05f)
    {
        float3 bpMirrorEnv = legacyEnvRad * bpSpecTint * (envMask * bpEnvGain * bpSpecAo * envShadowAtten);
        lit = lit * (1.0f - 0.96f * bpMirrorBoost) + bpMirrorEnv;
    }
    else if (envMask > 1e-4f)
    {
        // A shiny surface mirrors instead of showing its colour. A film of rain does both: what it takes from the colour
        // is in the albedo already, and its air-water clearcoat reflects the sky without squaring envMask to <1%.
        const float authoredEnv = max(envMask - envFromRain, 0.0f);
        if (authoredEnv > 1e-4f)
        {
            float legFres = 1.0f - NdotV;
            legFres = min(legFres * legFres + authoredEnv, 1.0f);
            float3 reflectedColor = legacyEnvRad * (authoredEnv * legFres * bpSpecAo * envShadowAtten);
            lit = lerp(lit, reflectedColor * 0.5f, authoredEnv);
        }
        if (envFromRain > 1e-4f)
        {
            const float rainOmv = saturate(1.0f - NdotV);
            const float rainOmv2 = rainOmv * rainOmv;
            const float rainFres = 0.05f + 0.30f * (rainOmv2 * rainOmv2);
            lit += legacyEnvRad * (envFromRain * rainFres * bpSpecAo * envShadowAtten);
        }
    }
    lit = max(0.0f, lit + emissiveTexRgb);
    if (allowAlphaGlare)
    {
        float curGlare = max(bpSpec.r, max(bpSpec.g, bpSpec.b));
        if (envMask > 1e-4f)
        {
            curGlare += saturate(max(legacyEnvRad.r, max(legacyEnvRad.g, legacyEnvRad.b))) * envMask * envShadowAtten;
        }
        if (legacyGloss > 1e-4f)
        {
            curGlare += saturate(max(bpGlossEnv.r, max(bpGlossEnv.g, bpGlossEnv.b))) * saturate(outAlpha * 4.0f);
        }
        curGlare = saturate(curGlare * (1.0f - saturate(legacyEmissiveMask)));
        outAlpha = saturate(max(outAlpha, curGlare * vertexAlpha));
    }
}
)") + std::string(R"(
float firedodoResolveWaterHeightAtWorldXY(float2 worldXY)
{
#ifdef FIREDODO_SM66_BINDLESS
    if (((uEepCelestialAndWaterFlags.w & 32u) != 0u) || ((uPunctualAndWaveBCounts.w & 1024u) != 0u))
    {
        const uint regionCount = min((uEepCelestialAndWaterFlags.w >> 8u) & 0xFFu, 32u);
        if (regionCount > 0u)
        {
            StructuredBuffer<FiredodoGpuRegionWaterEntry> regWaterBuf = ResourceDescriptorHeap[uSrvHeapFrameBase + 8228u];
            [loop]
            for (uint ri = 0u; ri < regionCount; ++ri)
            {
                const FiredodoGpuRegionWaterEntry entry = regWaterBuf[ri];
                if (entry.waterLevelAndFlags.z > 0.5f)
                {
                    const float2 regOrig = entry.regionOriginAndSize.xy;
                    const float2 regSize = entry.regionOriginAndSize.zw;
                    if (worldXY.x >= regOrig.x && worldXY.x < (regOrig.x + regSize.x) &&
                        worldXY.y >= regOrig.y && worldXY.y < (regOrig.y + regSize.y))
                    {
                        return entry.waterLevelAndFlags.x;
                    }
                }
            }
        }
    }
#endif
    return uLocalProbeCountAndParams.w;
}

float firedodoResolveWaterSurfaceZAtWorldXY(float3 worldCamRel, float2 worldXY)
{
    const float regionWaterZ = firedodoResolveWaterHeightAtWorldXY(worldXY);
#ifdef FIREDODO_SM66_BINDLESS
    if ((uWeatherWaterAndWaveParams.x > 1e-3f) &&
        (uWaterGlintAndFftParams.z > 0.5f) &&
        (uWaterDenseGridParams.w > 1e-3f))
    {
        Texture2DArray<float4> waves = ResourceDescriptorHeap[uSrvHeapFrameBase + 8192u];
        SamplerState waveSamp = SamplerDescriptorHeap[firedodoSamplerBankBase() + 11u];
        Texture2DArray<float> land = ResourceDescriptorHeap[uSrvHeapFrameBase + 8255u];
        SamplerState landSamp = SamplerDescriptorHeap[firedodoSamplerBankBase() + 8u];
        const uint packedX = uint(uWaterRegionWaveUvOffset.z + 0.5f);
        const uint packedY = uint(uWaterRegionWaveUvOffset.w + 0.5f);
        const float2 shift1 = float2(float(packedX & 63u), float(packedY & 63u));
        const float2 shift2 = float2(float((packedX >> 6u) & 15u), float((packedY >> 6u) & 15u));
        const float2 seaDir = uWaterSeaDirAndFoamShift.xy;
        const float horizDist = length(worldCamRel.xy);
        const float nearCamFade = (abs(worldCamRel.z) < 2.0f) ? smoothstep(0.65f, 2.80f, horizDist) : 1.0f;

        const float2 uv0a = worldXY * (1.0f / 184.0f) + uWaterRegionWaveUvOffset.xy;
        const float2 uv1a = (worldXY + shift1) * (1.0f / 47.0f);
        const float2 uv2a = (worldXY + shift2) * (1.0f / 11.0f);
        const float3 sumA = waves.SampleLevel(waveSamp, float3(uv0a, 0.0f), 0.0f).xyz
                          + waves.SampleLevel(waveSamp, float3(uv1a, 1.0f), 0.0f).xyz
                          + waves.SampleLevel(waveSamp, float3(uv2a, 2.0f), 0.0f).xyz;
        const float landA = firedodoOceanLand(land, landSamp, worldXY, uWaterTerrainHeightParams.xyz, uWaterFarLand.xyz);
        const float fadeA = firedodoOceanDepthFade(regionWaterZ - landA, uWaterSeaShape.x) * nearCamFade;
        const float3 moveA = firedodoOceanMove(sumA, uWaterSeaShape.xyz, seaDir) * fadeA;

        const float2 restEst = worldXY - moveA.xy;
        const float2 uv0b = restEst * (1.0f / 184.0f) + uWaterRegionWaveUvOffset.xy;
        const float2 uv1b = (restEst + shift1) * (1.0f / 47.0f);
        const float2 uv2b = (restEst + shift2) * (1.0f / 11.0f);
        const float3 sumB = waves.SampleLevel(waveSamp, float3(uv0b, 0.0f), 0.0f).xyz
                          + waves.SampleLevel(waveSamp, float3(uv1b, 1.0f), 0.0f).xyz
                          + waves.SampleLevel(waveSamp, float3(uv2b, 2.0f), 0.0f).xyz;
        const float landB = firedodoOceanLand(land, landSamp, restEst, uWaterTerrainHeightParams.xyz, uWaterFarLand.xyz);
        const float fadeB = firedodoOceanDepthFade(regionWaterZ - landB, uWaterSeaShape.x) * nearCamFade;
        const float3 moveB = firedodoOceanMove(sumB, uWaterSeaShape.xyz, seaDir) * fadeB;
        return regionWaterZ + moveB.z;
    }
#endif
    return regionWaterZ;
}

void firedodoApplyPassWaterClip(float3 worldCamRel)
{
#ifdef FIREDODO_SM66_BINDLESS
    const uint waterClipMode = (uPassModeAndFlags >> 12u) & 3u;
    if (waterClipMode != 0u)
    {
        const float3 fragWorldPos = worldCamRel + uCameraOriginAndTime.xyz;
        const float waterSurfaceZ = firedodoResolveWaterSurfaceZAtWorldXY(worldCamRel, fragWorldPos.xy);
        if (waterClipMode == 1u)
        {
            if (fragWorldPos.z > waterSurfaceZ)
            {
                discard;
            }
        }
        else if (waterClipMode == 2u)
        {
            if (fragWorldPos.z <= waterSurfaceZ)
            {
                discard;
            }
        }
    }
#endif
}

void firedodoApplyPassPlanarMirrorClip(float3 worldCamRel)
{
    // Bindless path clips against uPlanarMirrorPlaneAndActive via hardware SV_ClipDistance0 in VSLitMeshMain,
    // avoiding pixel-shader discard so Early-Z remains active on opaque planar mirror draws.
}

void firedodoResolveStockWaterFogParams(
    out float3 outFogColorLin,
    out float outKdUnderwater,
    out float outKdAbove,
    out float outKs,
    out float outE0,
    out bool outCamUnderwater)
{
    const float camWaterZ = firedodoResolveWaterHeightAtWorldXY(uCameraOriginAndTime.xy);
    const bool waterParamsValid = ((uEepCelestialAndWaterFlags.w & 1u) != 0u);
    if (waterParamsValid)
    {
        outCamUnderwater = (uEepCelestialAndWaterFlags.z != 0u) || (uCameraOriginAndTime.z < camWaterZ);
        outFogColorLin = max(uEepWaterFogColorAndDensityRaw.xyz, 0.0f);
        const float rawDensity = max(uEepWaterFogColorAndDensityRaw.w, 0.0f);
        const float fogMod = uEepUnderwaterFogParams.y;
        outKdAbove = (uEepUnderwaterFogParams.x >= 0.0f) ? max(uEepUnderwaterFogParams.x, 0.0f) : rawDensity;
        outKdUnderwater = (rawDensity > 0.0f)
            ? ((fogMod > 0.0f) ? pow(abs(rawDensity), clamp(fogMod, 0.0f, 10.0f)) : rawDensity)
            : 0.0f;
        outKs = max(uEepUnderwaterFogParams.z, 0.0f);
        outE0 = outCamUnderwater
            ? max(uEepUnderwaterFogParams.w, max(camWaterZ - uCameraOriginAndTime.z, 0.0f))
            : 0.0f;
    }
    else
    {
        outCamUnderwater = (uCameraOriginAndTime.z < camWaterZ);
        outFogColorLin = firedodoSrgbToLinearRgb(max(uEepWaterFogColorAndDensity.xyz, 0.0f));
        const float rawDensity = max(uEepWaterFogColorAndDensity.w, 0.0f);
        outKdAbove = rawDensity;
        outKdUnderwater = rawDensity;
        outKs = 1.0f / max(uPbrSelectedWorldLightAndLightnormY.w, 0.3f);
        outE0 = outCamUnderwater ? max(camWaterZ - uCameraOriginAndTime.z, 0.0f) : 0.0f;
    }
}

float3 firedodoApplyStockWaterFogStepLinear(
    float3 sceneLin,
    float waterPathLen,
    float rayDirZ,
    float3 fogColorLin,
    float kd,
    float ks,
    float e0,
    bool useOpaquePow17)
{
    const float l = max(waterPathLen, 0.0f);
    if (l <= 1e-6f || kd <= 1e-7f)
    {
        return sceneLin;
    }
    // Stock Second Life waterFogF.glsl + waterHazeF.glsl: F = 0.98 (ln(0.98) = -0.0202027073, 1.7 * ln(0.98) = -0.0343446024)
    const float kLn098 = -0.0202027073f;
    const float es = -clamp(rayDirZ, -1.0f, 1.0f);
    const float e0Term = exp(clamp(kLn098 * ks * max(e0, 0.0f), -40.0f, 0.0f));
    const float t1 = -kd * e0Term;
    const float t2 = kd + ks * es;
    float rawScatter = 0.0f;
    if (abs(t2) < 1e-5f)
    {
        rawScatter = -t1 * (-kLn098) * l;
    }
    else
    {
        const float t3 = exp(clamp(kLn098 * t2 * l, -40.0f, 20.0f)) - 1.0f;
        rawScatter = (t1 / t2) * t3;
    }
    const float L = (rawScatter > 0.0f) ? pow(abs(saturate(rawScatter)), 1.0f / 1.7f) : 0.0f;
    const float D = exp(clamp((useOpaquePow17 ? -0.0343446024f : kLn098) * l * kd, -40.0f, 0.0f));
    return sceneLin * D + fogColorLin * L;
}

#if defined(FIREDODO_SM66_BINDLESS) && defined(FIREDODO_HDR_WORLD_RTV)
// R91 (B9 / Graphics 4.10): Depth-exact 3D Froxel Volumetric Fog lookup for forward alpha & water.
float3 firedodoApplyVolFogFroxel3dLinear(float3 rgbLin, float2 svPosXY, float distMeters, float blendWeight)
{
    if ((uPunctualAndWaveBCounts.w & 16777216u) == 0u ||
        ((uPassModeAndFlags & 262144u) != 0u) ||
        ((uPassModeAndFlags & 0xFFu) >= 4u) ||
        blendWeight <= 1e-4f || distMeters <= 0.25f)
    {
        return rgbLin;
    }
    if (uViewportAndNearZ.x <= 0.5f || uViewportAndNearZ.y <= 0.5f)
    {
        return rgbLin;
    }
    const float2 suv = saturate(svPosXY * rcp(uViewportAndNearZ.xy));
    const float w = saturate(log(clamp(distMeters, 0.25f, 128.0f) * 4.0f) * 0.16029945f);
    Texture3D<float4> vfTex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8225u];
    SamplerState sClampUnbiased = SamplerDescriptorHeap[firedodoSamplerBankBase() + 8u];
    const float4 vf = vfTex.SampleLevel(sClampUnbiased, float3(suv, w), 0.0f);
    if (any(isnan(vf)) || any(isinf(vf)))
    {
        return rgbLin;
    }
    const float bw = saturate(blendWeight);
    const float trans = lerp(1.0f, clamp(vf.a, 0.25f, 1.0f), bw);
    const float3 scat = max(vf.rgb, 0.0f) * bw;
    return max(rgbLin, 0.0f) * trans + scat;
}
#endif

float4 firedodoEncodeUnlitSrgbOverlay(float3 srgbRgb, float outAlpha)
{
    const float3 clampedSrgb = clamp(srgbRgb, 0.0f, 4.0f);
#ifdef FIREDODO_HDR_WORLD_RTV
    return float4(firedodoSanitizeHdrRgb(firedodoSrgbToLinearRgb(clampedSrgb)), saturate(outAlpha));
#elif defined(FIREDODO_PBR_SDR_COLOR) && defined(FIREDODO_SDR_WORLD_RTV)
    return float4(firedodoSdrDecodeRgb(saturate(clampedSrgb)), saturate(outAlpha));
#else
    return float4(saturate(clampedSrgb), saturate(outAlpha));
#endif
}

#ifdef FIREDODO_NATIVE_MAIN_REVERSE_Z
static const bool kMainReverseZ = true;
#else
static const bool kMainReverseZ = false;
#endif
static const float kMainFarDepth = kMainReverseZ ? 0.0f : 1.0f;

bool isCameraInWaterExclusion()
{
    return (uPlanarMirrorParams.w > 0.5f) || ((uPunctualAndWaveBCounts.w & 8u) != 0u);
}

struct VSSkyOut
{
    float4 positionCS : SV_Position;
    float2 uv         : TEXCOORD0;
};

VSSkyOut VSSkyMain(uint vertexId : SV_VertexID)
{
    VSSkyOut o;
    o.uv = float2((vertexId << 1) & 2, vertexId & 2);
    const float farZ = isMainReverseZActive() ? 0.0f : 1.0f;
    o.positionCS = float4(o.uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f), farZ, 1.0f);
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

float3 skyHash33(float3 p3)
{
    p3 = frac(p3 * float3(0.1031f, 0.1030f, 0.0973f));
    p3 += dot(p3, p3.yxz + 33.33f);
    return frac((p3.xxy + p3.yxx) * p3.zyx);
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

// 3D SO(3)-invariant celestial-sphere starfield with Nyquist screen-footprint AA (0 shimmer under fine camera yaw)
float3 evaluateCelestialStars3D(float3 viewDir, float starBright, float skyPxAng)
{
    const float kGrid = 56.0f;
    const float3 pGrid = viewDir * kGrid;
    const float3 cell = floor(pGrid);
    const float3 rnd = skyHash33(cell);
    const float spawnSeed = frac(rnd.x * 0.6180339f + rnd.y * 0.3819660f + rnd.z * 0.7548777f);
    if (spawnSeed < 0.76f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float3 centerGrid = cell + float3(0.26f, 0.26f, 0.26f) + 0.48f * skyHash33(cell + 19.19f);
    const float3 starDir = normalize(centerGrid);
    const float angDist = length(cross(viewDir, starDir));
    const float effRad = clamp(max(0.0019f, skyPxAng * 2.05f), 0.0014f, 0.0044f);
    if (angDist >= effRad)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float q = angDist / effRad;
    const float window = 1.0f - q * q;
    const float profile = exp(-3.1f * q * q) * (window * window);
    const float areaNorm = clamp((0.0022f / effRad) * (0.0022f / effRad), 0.35f, 1.85f);
    const float mag = lerp(0.38f, 1.40f, saturate((spawnSeed - 0.76f) * (1.0f / 0.24f)));
    const float3 tint = lerp(float3(1.0f, 0.87f, 0.74f), float3(0.78f, 0.89f, 1.0f), rnd.z);
    const float horFade = smoothstep(0.03f, 0.24f, viewDir.z);
    return tint * (profile * areaNorm * mag * horFade * min(starBright, 2.5f) * 0.95f);
}
)") + std::string(R"(
// The closed clouds of the weather from below (linear). They have lighter and darker parts that drift with the other
// clouds. The clouds with volume bring shapes of their own, so with them this is only the light between them.
// domeAt: where the direction meets a flat layer of clouds.
float3 firedodoDeckSky(float3 viewDir, float2 domeAt)
{
    const bool withVolume = (uPunctualAndWaveBCounts.w & 268435456u) != 0u;
    // The drift starts over at 100. Over the last tenth of the way there the pattern turns into the one it starts with.
    const float2 drift = frac(uEepCloudScrollAndScale.xy * 0.01f);
    const float2 over = smoothstep(0.9f, 1.0f, drift);
    float lumps = 0.0f;
    [unroll]
    for (int i = 0; i < 4; ++i)
    {
        const float2 again = float2(i & 1, i >> 1);
        const float2 part = lerp(1.0f - over, over, again);
        [branch]
        if (part.x * part.y > 0.0f)
        {
            const float2 at = domeAt * 0.38f + (drift - again) * 140.0f;
            lumps += part.x * part.y * skyFbm4(at + 0.55f * skyFbm4(at * 1.7f + 11.3f)) * (1.0f / 0.9375f);
        }
    }
    const float uneven = (withVolume ? 0.10f : 0.34f) * smoothstep(0.03f, 0.32f, viewDir.z);
    return uWeatherDaylight.rgb * (firedodoOvercastDome(viewDir.z) * (1.0f + uneven * (2.0f * lumps - 1.0f)));
}

[earlydepthstencil]
float4 PSSkyMain(VSSkyOut input) : SV_Target0
{
    float2 ndc = float2(input.uv.x * 2.0f - 1.0f, 1.0f - input.uv.y * 2.0f);
    // Either endpoint defines the same camera-relative ray for a finite perspective projection.
#ifdef FIREDODO_SM66_BINDLESS
    float4 rayPoint = mul(uUnjitteredViewProj, float4(ndc.x, ndc.y, 1.0f, 1.0f));
#else
    float4 rayPoint = mul(uModelViewProjection, float4(ndc.x, ndc.y, 1.0f, 1.0f));
#endif
    float3 viewDir = normalize(rayPoint.xyz / max(abs(rayPoint.w), 1e-5f));
    // Uniform-control-flow derivatives for star AA and cloud mip selection (0 divergent-gradient warnings)
    const float3 dViewDx = ddx(viewDir);
    const float3 dViewDy = ddy(viewDir);
    const float skyPxAng = clamp(max(length(dViewDx), length(dViewDy)), 0.0004f, 0.008f);
    const float cloudScaleParam = max(uEepCloudScrollAndScale.z, 0.05f);
    const float2 cloudDomeBase = (viewDir.xy / (max(viewDir.z, 0.0f) + 0.22f)) * (1.35f / cloudScaleParam);
    const float2 dCloudDomeDx = ddx(cloudDomeBase);
    const float2 dCloudDomeDy = ddy(cloudDomeBase);

    // Stock Second Life spherical-cap dome (llvowlsky.cpp + lldrawpoolwlsky.cpp 120-deg basis permutation:
    // dome.x = world.y [North], dome.y = world.z [Up], dome.z = world.x [East]).
    const float3 pDirDome = float3(viewDir.y, viewDir.z, viewDir.x);
    const float tDome = -0.96f * pDirDome.y + sqrt(max(0.0f, 0.9216f * pDirDome.y * pDirDome.y + 0.0784f));
    const float3 domeUnitPt = float3(0.0f, 0.96f, 0.0f) + pDirDome * tDome;
    const float2 rawDomeUv = float2((-domeUnitPt.z + 1.0f) * 0.5f, (-domeUnitPt.x + 1.0f) * 0.5f);
    const float stockCloudScaleSafe = max(uEepCloudScrollAndScale.z, 0.001f);
    const float2 stockVaryTc0 = (float2(-rawDomeUv.x, rawDomeUv.y) - 0.5f) / stockCloudScaleSafe + 0.5f;
    const float2 dStockTc0Dx = ddx(stockVaryTc0);
    const float2 dStockTc0Dy = ddy(stockVaryTc0);

    float3 sunDir = (dot(uSunDirAndIntensity.xyz, uSunDirAndIntensity.xyz) > 1e-8f)
        ? normalize(uSunDirAndIntensity.xyz)
        : float3(0.35f, 0.45f, 0.82f);
    const float skyHdrScale = max(abs(uEepSunColorAndIntensity.w), 0.05f);
    const bool eepParamsValid = ((uEepCelestialAndWaterFlags.w & 1u) != 0u);
    const float moonDirLenSq = dot(uEepMoonDirAndPhase.xyz, uEepMoonDirAndPhase.xyz);

    if (eepParamsValid)
    {
        // Exact per-pixel stock Firestorm 7.2.5 skyV.glsl + skyF.glsl + moonF.glsl + sunDiscF.glsl + cloudsV.glsl + cloudsF.glsl
        const bool isSunUpFlag = (uEepCelestialAndWaterFlags.x != 0u);
        const bool hasCustomSunTex = (uEepCelestialAndWaterFlags.y != 0u);
        const bool hasWorldLight = (dot(uPbrSelectedWorldLightAndLightnormY.xyz, uPbrSelectedWorldLightAndLightnormY.xyz) > 1e-6f);
        const float3 rawLightWS = hasWorldLight
            ? normalize(uPbrSelectedWorldLightAndLightnormY.xyz)
            : (isSunUpFlag ? sunDir : ((moonDirLenSq > 1e-5f) ? (uEepMoonDirAndPhase.xyz * rsqrt(moonDirLenSq)) : sunDir));
        const float lightElevClamped = hasWorldLight ? uPbrSelectedWorldLightAndLightnormY.w : max(rawLightWS.z, -0.1f);
        const float3 lightnormDome = float3(rawLightWS.y, lightElevClamped, rawLightWS.x);

        const float3 blueHorizon = uEepRawBlueHorizonAndHazeHorizon.xyz;
        const float hazeHorizon = uEepRawBlueHorizonAndHazeHorizon.w;
        const float3 blueDensity = uEepRawBlueDensityAndHazeDensity.xyz;
        const float hazeDensity = uEepRawBlueDensityAndHazeDensity.w;
        const float3 sunlightColorRaw = uEepRawSunlightAndDensityMult.xyz;
        const float densityMult = uEepRawSunlightAndDensityMult.w;
        const float3 moonlightColorRaw = uEepRawMoonlightAndDistMult.xyz;
        const float3 ambientColorRaw = uEepRawAmbientAndMaxY.xyz;
        const float maxY = max(uEepRawAmbientAndMaxY.w, 1.0f);
        const float3 glowParams = uEepGlowAndSunMoonFactor.xyz;
        const float sunMoonGlowFactor = uEepGlowAndSunMoonFactor.w;
        const float3 cloudColorRaw = uEepRawCloudColorAndStarGated.xyz;
        const float starBrightGated = isSunUpFlag ? 0.0f : max(uEepRawCloudColorAndStarGated.w, 0.0f);
        const float cloudShadow = uEepCloudPosDensity1.w;

        // skyV.glsl:78-98 — spherical dome vertex at R=15000m (15000 = 45000 * 0.333333) + vec3(0, 50, 0)
        const float3 relPosUnclamped = pDirDome * (tDome * 15000.0f) + float3(0.0f, 50.0f, 0.0f);
        const float3 relPos = (relPosUnclamped.y > 0.0f)
            ? (relPosUnclamped * (maxY / max(relPosUnclamped.y, 1e-4f)))
            : (relPosUnclamped * (-32000.0f / min(relPosUnclamped.y, -1e-4f)));
        const float relPosLen = max(length(relPos), 1e-4f);
        const float3 relPosNorm = relPos / relPosLen;
        const float relPosLightnormDot = dot(relPosNorm, lightnormDome);

        // skyV.glsl:104-140
        float3 skySunlight = isSunUpFlag ? sunlightColorRaw : (moonlightColorRaw * 0.7f);
        const float3 lightAtten = (blueDensity + hazeDensity * 0.25f) * (densityMult * maxY);
        const float3 combinedHazeDenom = max(abs(blueDensity) + abs(hazeDensity), float3(1e-6f, 1e-6f, 1e-6f));
        const float3 blueWeight = blueDensity / combinedHazeDenom;
        const float3 hazeWeight = hazeDensity / combinedHazeDenom;
        const float offAxis = 1.0f / max(1e-6f, max(0.0f, relPosNorm.y) + lightnormDome.y);
        skySunlight *= exp(-clamp(lightAtten * offAxis, -40.0f, 40.0f));

        const float densityDist = relPosLen * densityMult;
        float3 combinedHaze = exp(-clamp(combinedHazeDenom * densityDist, 0.0f, 40.0f));

        const float glowBaseAngle = max(1.0f - relPosLightnormDot, 0.001f) * max(glowParams.x, 1e-5f);
        const float rawGlowPow = min(pow(glowBaseAngle, glowParams.z), 65504.0f);
        const float hazeGlowSky = (sunMoonGlowFactor < 1.0f) ? 0.0f : (sunMoonGlowFactor * (rawGlowPow + 0.25f));
        const float hazeGlowCloud = (sunMoonGlowFactor < 1.0f) ? 0.0f : ((rawGlowPow * sunMoonGlowFactor) + 0.25f);

        // skyV.glsl:142-165 + skyF.glsl:114-115
        float3 skyColor = (blueHorizon * blueWeight * (skySunlight + ambientColorRaw) +
                           (hazeHorizon * hazeWeight) * (skySunlight * hazeGlowSky + ambientColorRaw)) * (1.0f - combinedHaze);
        const float3 skyAmbientBelow = ambientColorRaw + max(float3(0.0f, 0.0f, 0.0f), 1.0f - ambientColorRaw) * (cloudShadow * 0.5f);
        const float3 skySunlightBelow = skySunlight * max(0.0f, 1.0f - cloudShadow);
        const float3 addBelowCloud = blueHorizon * blueWeight * (skySunlightBelow + skyAmbientBelow) +
                                     (hazeHorizon * hazeWeight) * (skySunlightBelow * hazeGlowSky + skyAmbientBelow);
        const float3 sqrtCombinedHaze = sqrt(max(combinedHaze, 0.0f));
        skyColor += (addBelowCloud - skyColor) * (1.0f - sqrt(max(sqrtCombinedHaze, 0.0f)));
        float3 skySrgb2x = clamp(skyColor * 2.0f, 0.0f, 5.0f);

        // Moon disc (moonF.glsl parity: NO invented phase terminator crescent shadow; transparent texels <= 2/255 discarded)
        float moonAlpha = 0.0f;
        float3 moonRgb2x = float3(0.0f, 0.0f, 0.0f);
        const float moonBright = max(uEepStarAndCelestialParams.w, 0.0f);
        if (moonDirLenSq > 1e-5f && moonBright > 0.001f && viewDir.z > -0.04f)
        {
            const float3 moonDir = uEepMoonDirAndPhase.xyz * rsqrt(moonDirLenSq);
            if (moonDir.z > 0.0f)
            {
                const float moonFade = saturate(moonDir.z * moonDir.z * 4.0f);
                const float moonAngRad = clamp(
                    (uEepStarAndCelestialParams.z > 0.005f) ? uEepStarAndCelestialParams.z : 0.048f,
                    0.012f, 0.28f);
                const float sinMoonR = sin(moonAngRad);
                if (dot(viewDir, moonDir) > cos(moonAngRad * 1.15f))
                {
                    float3 upRef = (dot(uEepMoonBasisUpAndScale.xyz, uEepMoonBasisUpAndScale.xyz) > 1e-4f)
                        ? normalize(uEepMoonBasisUpAndScale.xyz)
                        : float3(0.0f, 0.0f, 1.0f);
                    if (abs(dot(upRef, moonDir)) > 0.97f)
                    {
                        upRef = float3(0.0f, 1.0f, 0.0f);
                    }
                    const float3 moonRight = normalize(cross(upRef, moonDir));
                    const float3 moonUp = cross(moonDir, moonRight);
                    const float2 mDisc = float2(dot(viewDir, moonRight), dot(viewDir, moonUp)) / max(sinMoonR, 1e-4f);
                    if (abs(mDisc.x) < 1.0f && abs(mDisc.y) < 1.0f)
                    {
                        bool drewTexMoon = false;
#ifdef FIREDODO_SM66_BINDLESS
                        if (uEepSkyTexSlots.z >= 6u)
                        {
                            drewTexMoon = true;
                            Texture2D<float4> moonTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(uEepSkyTexSlots.z, 32767u))];
                            SamplerState sClampUnbiased = SamplerDescriptorHeap[firedodoSamplerBankBase() + 8u];
                            const float2 moonUv = mDisc * float2(0.5f, -0.5f) + 0.5f;
                            const float4 mSample = moonTex.SampleLevel(sClampUnbiased, moonUv, 0.0f);
                            if (mSample.a > (2.0f / 255.0f))
                            {
                                moonAlpha = saturate(mSample.a * moonFade * smoothstep(-0.02f, 0.04f, viewDir.z));
                                moonRgb2x = mSample.rgb * moonBright;
                            }
                        }
#endif
                        if (!drewTexMoon)
                        {
                            const float rSq = dot(mDisc, mDisc);
                            if (rSq < 1.0f)
                            {
                                const float aaLimb = max(skyPxAng / max(sinMoonR, 1e-4f) * 1.5f, 0.025f);
                                const float limbMask = 1.0f - smoothstep(1.0f - aaLimb, 1.0f, sqrt(rSq));
                                const float3 procMoon = float3(0.86f, 0.88f, 0.93f) * (0.78f + 0.22f * skyFbm4(mDisc * 3.1f + float2(4.2f, 7.7f)));
                                moonAlpha = saturate(limbMask * moonFade * smoothstep(-0.02f, 0.04f, viewDir.z));
                                moonRgb2x = procMoon * moonBright;
                            }
                        }
                    }
                }
            }
        }

        // Stars: strictly 0 when sun is up (zero daytime star spikes!)
        if (starBrightGated > 0.005f && viewDir.z > 0.02f && moonAlpha < 0.99f)
        {
            skySrgb2x += evaluateCelestialStars3D(viewDir, starBrightGated, skyPxAng) * (1.0f - moonAlpha);
        }

        // Custom sun disc (sunDiscF.glsl: ONLY drawn when custom non-null sun texture is active; default sun comes 100% from haze_glow)
        float sunDiscAlpha = 0.0f;
        float3 sunDiscRgb2x = float3(0.0f, 0.0f, 0.0f);
#ifdef FIREDODO_SM66_BINDLESS
        if (hasCustomSunTex && isSunUpFlag && uEepSkyTexSlots.y >= 6u && viewDir.z > -0.05f)
        {
            const float cosThetaSun = dot(viewDir, sunDir);
            const float sunScale = max(uEepSunBasisUpAndScale.w, 0.25f);
            const float sunAngRad = clamp(
                ((uEepStarAndCelestialParams.y > 0.005f) ? uEepStarAndCelestialParams.y : 0.055f) * sunScale,
                0.012f, 0.32f);
            const float sinSunR = sin(sunAngRad);
            if (cosThetaSun > cos(sunAngRad * 1.15f))
            {
                float3 sUpRef = (dot(uEepSunBasisUpAndScale.xyz, uEepSunBasisUpAndScale.xyz) > 1e-4f)
                    ? normalize(uEepSunBasisUpAndScale.xyz)
                    : float3(0.0f, 0.0f, 1.0f);
                if (abs(dot(sUpRef, sunDir)) > 0.97f)
                {
                    sUpRef = float3(0.0f, 1.0f, 0.0f);
                }
                const float3 sunRight = normalize(cross(sUpRef, sunDir));
                const float3 sunUp = cross(sunDir, sunRight);
                const float2 sDisc = float2(dot(viewDir, sunRight), dot(viewDir, sunUp)) / max(sinSunR, 1e-4f);
                if (abs(sDisc.x) < 1.0f && abs(sDisc.y) < 1.0f)
                {
                    Texture2D<float4> sunTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(uEepSkyTexSlots.y, 32767u))];
                    SamplerState sClampUnbiased = SamplerDescriptorHeap[firedodoSamplerBankBase() + 8u];
                    const float2 sunUv = sDisc * float2(0.5f, -0.5f) + 0.5f;
                    const float4 sSample = sunTex.SampleLevel(sClampUnbiased, sunUv, 0.0f);
                    sunDiscAlpha = saturate(sSample.a * smoothstep(-0.03f, 0.04f, viewDir.z));
                    sunDiscRgb2x = sSample.rgb;
                }
            }
        }
#endif
)") + std::string(R"(
        // Clouds: exact stock cloudsV.glsl + cloudsF.glsl dual-octave + 1 - alpha2 volumetric self-shadowing
        float cloudAlpha1 = 0.0f;
        float3 cloudSrgb2x = float3(0.0f, 0.0f, 0.0f);
        const float rawCloudScale = uEepCloudScrollAndScale.z;
        const float altBlendFactor = (relPosUnclamped.y < 0.0f)
            ? 0.0f
            : saturate((relPosUnclamped.y + 512.0f) / maxY);
        if (rawCloudScale >= 0.001f && altBlendFactor > 0.0f && (cloudShadow > 0.001f || uEepCloudPosDensity1.z > 0.001f))
        {
            // cloudsV.glsl:117-187
            const float3 cloudSunAtm = sunlightColorRaw * exp(-clamp(lightAtten * offAxis, -40.0f, 40.0f));
            const float3 cloudTmpAmb = ambientColorRaw + (1.0f - ambientColorRaw) * (cloudShadow * 0.5f);
            const float3 cloudSunBelow = cloudSunAtm * (1.0f - cloudShadow);
            const float3 cloudAddBelow = blueHorizon * blueWeight * (cloudSunBelow + cloudTmpAmb) +
                                         (hazeHorizon * hazeWeight) * (cloudSunBelow * hazeGlowCloud + cloudTmpAmb);
            const float cloudOffAxis = 1.0f / max(1e-6f, lightnormDome.y * 2.0f);
            const float3 cloudDirectSun = sunlightColorRaw * exp(-clamp(lightAtten * cloudOffAxis, -40.0f, 40.0f));
            const float3 varyCloudColorSun = (cloudDirectSun * hazeGlowCloud) * cloudColorRaw * sqrtCombinedHaze;
            const float3 varyCloudColorAmbient = (cloudTmpAmb * cloudColorRaw) * sqrtCombinedHaze +
                                                 cloudAddBelow * (1.0f - sqrtCombinedHaze);
            float cloudDensity = 2.0f * (cloudShadow - 0.25f);

            const float2 varyTc0 = stockVaryTc0;
            const float2 varyTc1 = varyTc0 + float2(lightnormDome.x, lightnormDome.z) * 0.0125f;
            const float2 varyTc2 = varyTc0 * 16.0f;
            const float2 varyTc3 = varyTc1 * 16.0f;

            const float2 rawPos1 = uEepCloudPosDensity1.xy;
            const float2 rawScroll = uEepCloudScrollAndScale.xy;
            const bool scrollAlreadyHasPos1 = (dot(rawPos1, rawPos1) > 1e-8f) &&
                                              (abs(rawScroll.x - rawPos1.x) < 1e-5f) &&
                                              (abs(rawScroll.y - rawPos1.y) < 1e-5f);
            const float2 cloudPos1 = scrollAlreadyHasPos1 ? rawScroll : (rawPos1 + rawScroll);
            const float cloudDens1 = uEepCloudPosDensity1.z;
            const float2 cloudPos2 = uEepCloudPosDensity2.xy;
            const float cloudDens2 = uEepCloudPosDensity2.z;
            const float cloudVariance = uEepCloudPosDensity2.w;
            const float varScale = cloudVariance * (1.0f - rawCloudScale * 0.25f);

            float sDistX = 0.5f, sDistY = 0.5f, sDist2X = 0.5f, sDist2Y = 0.5f;
            float nUv1 = 0.5f, nUv2 = 0.5f, nUv3 = 0.5f;
#ifdef FIREDODO_SM66_BINDLESS
            if (uEepSkyTexSlots.x >= 6u)
            {
                Texture2D<float4> cloudTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(uEepSkyTexSlots.x, 32767u))];
                SamplerState wrapSamp = SamplerDescriptorHeap[firedodoSamplerBankBase() + 0u];
                if (abs(varScale) > 1e-6f)
                {
                    sDistX  = cloudTex.SampleGrad(wrapSamp, varyTc0 * 0.125f, dStockTc0Dx * 0.125f, dStockTc0Dy * 0.125f).r;
                    sDistY  = cloudTex.SampleGrad(wrapSamp, (varyTc2 + varyTc0) * 0.0625f, dStockTc0Dx * 1.0625f, dStockTc0Dy * 1.0625f).r;
                    sDist2X = cloudTex.SampleGrad(wrapSamp, (varyTc0 + varyTc2) * 0.25f, dStockTc0Dx * 4.25f, dStockTc0Dy * 4.25f).r;
                    sDist2Y = cloudTex.SampleGrad(wrapSamp, (varyTc3 + varyTc1) * 0.125f, dStockTc0Dx * 2.125f, dStockTc0Dy * 2.125f).r;
                }
                const float2 disturbance = float2(sDistX, sDistY) * varScale;
                const float2 disturbance2 = float2(sDist2X, sDist2Y) * varScale;
                const float densityVariance = min(1.0f, (disturbance.x * 2.0f + disturbance.y * 2.0f + disturbance2.x + disturbance2.y) * 4.0f);
                cloudDensity *= (1.0f - densityVariance * densityVariance);

                const float2 uv1 = varyTc0 + cloudPos1 + disturbance * 0.2f;
                const float2 uv2 = varyTc1 + cloudPos1;
                const float2 uv3 = varyTc2 + cloudPos2;
                nUv1 = cloudTex.SampleGrad(wrapSamp, uv1, dStockTc0Dx, dStockTc0Dy).r;
                nUv3 = cloudTex.SampleGrad(wrapSamp, uv3, dStockTc0Dx * 16.0f, dStockTc0Dy * 16.0f).r;
                nUv2 = cloudTex.SampleGrad(wrapSamp, uv2, dStockTc0Dx, dStockTc0Dy).r;
            }
            else
#endif
            {
                const float2 disturbance = float2(skyFbm4(varyTc0 * 0.5f), skyFbm4((varyTc2 + varyTc0) * 0.25f)) * varScale;
                const float2 disturbance2 = float2(skyFbm4((varyTc0 + varyTc2) * 1.0f), skyFbm4((varyTc3 + varyTc1) * 0.5f)) * varScale;
                const float densityVariance = min(1.0f, (disturbance.x * 2.0f + disturbance.y * 2.0f + disturbance2.x + disturbance2.y) * 4.0f);
                cloudDensity *= (1.0f - densityVariance * densityVariance);
                const float2 uv1 = varyTc0 + cloudPos1 + disturbance * 0.2f;
                const float2 uv2 = varyTc1 + cloudPos1;
                const float2 uv3 = varyTc2 + cloudPos2;
                nUv1 = skyFbm4(uv1 * 4.0f);
                nUv3 = skyFbm4(uv3 * 2.0f);
                nUv2 = skyFbm4(uv2 * 4.0f);
            }

            // cloudsF.glsl:91-115
            float a1 = (nUv1 - 0.5f) + (nUv3 - 0.5f) * cloudDens2;
            a1 = saturate(max(a1 + cloudDensity, 0.0f) * 10.0f * cloudDens1);
            a1 = 1.0f - a1 * a1;
            a1 = 1.0f - a1 * a1;
            cloudAlpha1 = saturate(a1 * altBlendFactor);

            float a2 = (nUv2 - 0.5f);
            a2 = saturate(max(a2 + cloudDensity, 0.0f) * 2.5f * cloudDens1);
            a2 = 1.0f - a2;
            a2 = 1.0f - a2 * a2;

            cloudSrgb2x = saturate(varyCloudColorSun * (1.0f - a2) + varyCloudColorAmbient) * 2.0f;
        }

#ifdef FIREDODO_HDR_WORLD_RTV
        // Stock OpenGL blends moon, sunDisc, and clouds into linear FP16 deferred attachment (srgb_to_linear * sky_hdr_scale);
        // NOTE: NEVER apply underwater fog in PSSkyMain (water surface / scene handles underwater fog once).
        float3 hdrSky = firedodoSrgbToLinearRgb(max(skySrgb2x, 0.0f)) * skyHdrScale;
        if (moonAlpha > 0.0f)
        {
            hdrSky = lerp(hdrSky, firedodoSrgbToLinearRgb(max(moonRgb2x, 0.0f)) * skyHdrScale, moonAlpha);
        }
        if (sunDiscAlpha > 0.0f)
        {
            hdrSky = lerp(hdrSky, firedodoSrgbToLinearRgb(max(sunDiscRgb2x, 0.0f)) * skyHdrScale, sunDiscAlpha);
        }
        if (cloudAlpha1 > 0.0f)
        {
            // Phase 4: Softly attenuate the flat 2D EEP cloud dome when quarter-res 3D volumetric clouds are active
            // so 2D and 3D clouds do not double-stack while keeping a soft far-horizon haze floor.
            const float vol3dAtten = ((uPunctualAndWaveBCounts.w & 268435456u) != 0u)
                ? (1.0f - saturate(uWeatherVolCloudAndLightningParams.x) * 0.85f)
                : 1.0f;
            hdrSky = lerp(hdrSky, firedodoSrgbToLinearRgb(max(cloudSrgb2x, 0.0f)) * skyHdrScale, cloudAlpha1 * vol3dAtten);
        }
        if (uWeatherDaylight.w > 0.0f)
        {
            hdrSky = lerp(hdrSky, firedodoDeckSky(viewDir, cloudDomeBase), uWeatherDaylight.w);
        }
        // Phase 4: Storm / Thunderstorm sheet-lightning glow in sky dome synchronized with thunder delay
        if (uWeatherVolCloudAndLightningParams.y > 1e-3f && viewDir.z > -0.05f)
        {
            const float2 rH = normalize(viewDir.xy + float2(1e-5f, 0.0f));
            const float align = saturate(dot(rH, uWeatherVolCloudAndLightningParams.zw) * 0.5f + 0.5f);
            const float skyFlash = saturate(uWeatherVolCloudAndLightningParams.y) * (0.24f + 1.25f * pow(align, 4.0f)) * smoothstep(-0.04f, 0.25f, viewDir.z);
            hdrSky += float3(0.72f, 0.84f, 1.0f) * (skyFlash * max(skyHdrScale, 0.45f));
        }
        // R85 (A4): Sky writes 0.0 into HDR alpha glow mask channel so bright sky uses normal luminance bloom only.
        return float4(firedodoSanitizeHdrRgb(hdrSky), 0.0f);
#else
        float3 srgbComp = skySrgb2x;
        if (moonAlpha > 0.0f)
        {
            srgbComp = lerp(srgbComp, moonRgb2x, moonAlpha);
        }
        if (sunDiscAlpha > 0.0f)
        {
            srgbComp = lerp(srgbComp, sunDiscRgb2x, sunDiscAlpha);
        }
        if (cloudAlpha1 > 0.0f)
        {
            srgbComp = lerp(srgbComp, cloudSrgb2x, cloudAlpha1);
        }
        if (uWeatherDaylight.w > 0.0f)
        {
            srgbComp = lerp(srgbComp, firedodoLinearToSrgbRgb(firedodoDeckSky(viewDir, cloudDomeBase) / skyHdrScale), uWeatherDaylight.w);
        }
        float3 mappedEep = pow(acesFilmic(srgbComp * 0.5f), 1.0f / 2.2f);
#ifdef FIREDODO_SDR_WORLD_RTV
        return float4(firedodoSdrDecodeRgb(saturate(mappedEep)), 1.0f);
#else
        return float4(mappedEep, 1.0f);
#endif
#endif
    }

    const bool sunIsUp = (uEepSunColorAndIntensity.w > 0.05f);
    const bool eepSkyWaveB = ((uPunctualAndWaveBCounts.w & 32u) != 0u);
    float zenith = saturate(viewDir.z * 0.85f + 0.15f);
    float3 zenithCol = uEepSkyZenithAndMoon.xyz;
    float3 horizonCol = uEepSkyHorizonAndHaze.xyz;
    float3 groundCol = uEepAmbientColorAndProbeAmb.xyz * 0.45f;
    float skyHorWeight = 1.0f - pow(zenith, 0.65f);
    if (uPbrScalesAndDensity.z > 0.0f && viewDir.z >= 0.0f)
    {
        float combMean = max(0.25f, dot(abs(uPbrBlueDensityAndHazeDensity.xyz) + abs(uPbrBlueDensityAndHazeDensity.w), float3(0.333333f, 0.333333f, 0.333333f)));
        float tauZen = clamp(combMean * uPbrScalesAndDensity.z * max(uPbrScalesAndDensity.w, 100.0f), 0.06f, 2.5f);
        float extZen = 1.0f - exp(-tauZen);
        float tauRay = min(32.0f, tauZen / max(viewDir.z, 0.025f));
        float extRay = 1.0f - exp(-tauRay);
        skyHorWeight = pow(saturate((extRay - extZen) / max(1.0f - extZen, 1e-3f)), 0.82f);
    }
    float3 sky = (viewDir.z < 0.0f)
        ? lerp(horizonCol, groundCol, saturate(-viewDir.z * 2.5f))
        : lerp(zenithCol, horizonCol, skyHorWeight);
    float cosTheta = dot(viewDir, sunDir);
    float mie = 0.0f;
    if (cosTheta > 0.0f)
    {
        float c1 = min(cosTheta, 1.0f);
        float c2 = c1 * c1;
        float c4 = c2 * c2;
        float c8 = c4 * c4;
        float c12 = c8 * c4;
        float c16 = c8 * c8;
        float c32 = c16 * c16;
        float c64 = c32 * c32;
        float c128 = c64 * c64;
        float c256 = c128 * c128;
        mie = c12 * 0.35f + c256 * 1.65f;
    }
    float3 sunDiskCol = sunIsUp
        ? (uEepSunColorAndIntensity.xyz * 2.25f + float3(0.35f, 0.28f, 0.16f))
        : (uEepSunColorAndIntensity.xyz * 2.20f + float3(0.18f, 0.22f, 0.30f));
    float3 solarGlowAdd = sunDiskCol * mie;

    // Moon billboard (moonF.glsl parity: no invented crescent terminator shadow)
    float moonSolidOcclusion = 0.0f;
    float3 moonSrgbContrib = float3(0.0f, 0.0f, 0.0f);
    const float moonBright = eepSkyWaveB ? max(uEepStarAndCelestialParams.w, 0.0f) : (sunIsUp ? 0.0f : 0.85f);
    const bool renderMoonDisc = (moonDirLenSq > 1e-5f) && (moonBright > 0.01f) &&
                                (eepSkyWaveB || (uEepSkyTexSlots.z > 0u) || !sunIsUp);
    if (renderMoonDisc && viewDir.z > -0.04f)
    {
        const float3 moonDir = uEepMoonDirAndPhase.xyz * rsqrt(moonDirLenSq);
        const float moonAngRad = clamp(
            (uEepStarAndCelestialParams.z > 0.005f) ? uEepStarAndCelestialParams.z : 0.048f,
            0.012f, 0.28f);
        const float sinMoonR = sin(moonAngRad);
        const float cosMoonLimb = cos(moonAngRad * 1.15f);
        if (dot(viewDir, moonDir) > cosMoonLimb)
        {
            float3 upRef = (dot(uEepMoonBasisUpAndScale.xyz, uEepMoonBasisUpAndScale.xyz) > 1e-4f)
                ? normalize(uEepMoonBasisUpAndScale.xyz)
                : float3(0.0f, 0.0f, 1.0f);
            if (abs(dot(upRef, moonDir)) > 0.97f)
            {
                upRef = float3(0.0f, 1.0f, 0.0f);
            }
            const float3 moonRight = normalize(cross(upRef, moonDir));
            const float3 moonUp = cross(moonDir, moonRight);
            const float2 mDisc = float2(dot(viewDir, moonRight), dot(viewDir, moonUp)) / max(sinMoonR, 1e-4f);
            const float rSq = dot(mDisc, mDisc);
            if (rSq < 1.0f)
            {
                const float r = sqrt(rSq);
                const float aaLimb = max(skyPxAng / max(sinMoonR, 1e-4f) * 1.5f, 0.025f);
                const float limbMask = 1.0f - smoothstep(1.0f - aaLimb, 1.0f, r);
                float3 moonAlbedo = float3(0.86f, 0.88f, 0.93f) * (0.78f + 0.22f * skyFbm4(mDisc * 3.1f + float2(4.2f, 7.7f)));
                float moonTexMask = limbMask;
#ifdef FIREDODO_SM66_BINDLESS
                if (uEepSkyTexSlots.z >= 6u)
                {
                    Texture2D<float4> moonTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(uEepSkyTexSlots.z, 32767u))];
                    SamplerState sClampUnbiased = SamplerDescriptorHeap[firedodoSamplerBankBase() + 8u];
                    const float2 moonUv = mDisc * float2(0.5f, -0.5f) + 0.5f;
                    const float4 mSample = moonTex.SampleLevel(sClampUnbiased, moonUv, 0.0f);
                    moonAlbedo = mSample.rgb;
                    moonTexMask = (mSample.a > (2.0f / 255.0f)) ? mSample.a : 0.0f;
                }
#endif
                const float horFadeMoon = smoothstep(-0.02f, 0.08f, viewDir.z);
                moonSolidOcclusion = moonTexMask * horFadeMoon;
                moonSrgbContrib = moonAlbedo * (moonBright * moonSolidOcclusion);
            }
        }
    }

    // 3D Celestial-Sphere Stars (strictly gated off during daytime)
    const float starBright = sunIsUp
        ? 0.0f
        : (eepSkyWaveB ? max(uEepSkyZenithAndMoon.w, uEepStarAndCelestialParams.x) : uEepSkyZenithAndMoon.w);
    if (starBright > 0.03f && viewDir.z > 0.03f && moonSolidOcclusion < 0.99f)
    {
        sky += evaluateCelestialStars3D(viewDir, starBright, skyPxAng) * (1.0f - moonSolidOcclusion);
    }
    sky = lerp(sky, max(sky, moonSrgbContrib), saturate(moonSolidOcclusion));
    sky += solarGlowAdd;
)") + std::string(R"(
    const float cloudDens = clamp(uEepCloudColorAndDensity.w, 0.0f, 2.0f);
    const float cloudCov = eepSkyWaveB
        ? saturate(uEepCloudScrollAndScale.w)
        : saturate(uEepCloudColorAndDensity.w);
    if (viewDir.z > 0.02f && cloudCov > 0.015f && cloudDens > 0.015f)
    {
        float cloudAlpha = 0.0f;
        float3 cloudCol = uEepCloudColorAndDensity.xyz;
#ifdef FIREDODO_SM66_BINDLESS
        if (uEepSkyTexSlots.x >= 6u)
        {
            Texture2D<float4> cloudTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(uEepSkyTexSlots.x, 32767u))];
            SamplerState wrapSamp = SamplerDescriptorHeap[firedodoSamplerBankBase() + 0u];
            const float2 scroll = uEepCloudScrollAndScale.xy;
            const float2 cUv0 = cloudDomeBase + scroll;
            const float2 cUv1 = cloudDomeBase * 2.13f - scroll * 1.35f + float2(0.37f, 0.61f);
            const float n0 = cloudTex.SampleGrad(wrapSamp, cUv0, dCloudDomeDx, dCloudDomeDy).r;
            const float n1 = cloudTex.SampleGrad(wrapSamp, cUv1, dCloudDomeDx * 2.13f, dCloudDomeDy * 2.13f).r;
            const float varianceW = clamp(uEepMoonBasisUpAndScale.w, 0.05f, 0.85f);
            const float cloudSignal = lerp(n0, n0 * 0.64f + n1 * 0.36f, saturate(varianceW * 1.8f));
            const float edgeLo = lerp(0.74f, 0.16f, cloudCov);
            if (cloudSignal > edgeLo)
            {
                const float edgeHi = min(0.98f, edgeLo + lerp(0.30f, 0.14f, saturate(cloudDens * 0.6f)));
                const float shape = smoothstep(edgeLo, edgeHi, cloudSignal);
                const float2 sunOff = sunDir.xy * (0.042f / cloudScaleParam);
                const float nSun = cloudTex.SampleGrad(wrapSamp, cUv0 + sunOff, dCloudDomeDx, dCloudDomeDy).r * 0.68f +
                                   cloudTex.SampleGrad(wrapSamp, cUv1 + sunOff * 1.9f, dCloudDomeDx * 2.13f, dCloudDomeDy * 2.13f).r * 0.32f;
                const float optDepthToSun = saturate((nSun - edgeLo) * 2.2f * cloudDens);
                const float selfShadow = exp(-optDepthToSun * 1.65f);
                const float fwdScatter = pow(saturate(cosTheta), 8.0f) * (1.0f - shape * 0.55f) +
                                         pow(saturate(cosTheta * 0.5f + 0.5f), 3.0f) * 0.25f;
                const float3 cloudTint = max(uEepCloudColorAndDensity.xyz, horizonCol * 0.45f);
                const float3 ambientCloud = lerp(zenithCol, horizonCol, 0.52f) * 0.65f + cloudTint * 0.48f;
                const float3 sunlitCloud = cloudTint * (0.85f + 0.65f * selfShadow) + sunDiskCol * (0.28f * fwdScatter * (0.35f + 0.65f * selfShadow));
                cloudCol = lerp(ambientCloud, sunlitCloud, saturate(0.25f + 0.75f * selfShadow));
                const float horizonFade = smoothstep(0.02f, 0.18f, viewDir.z);
                cloudAlpha = saturate(shape * min(1.25f, cloudDens * 1.35f)) * horizonFade * min(0.95f, cloudCov * 1.18f);
            }
        }
        else
#endif
        {
            float2 cloudPlaneUv = (viewDir.xy / (viewDir.z + 0.18f)) * 4.2f + uEepCloudScrollAndScale.xy;
            float edgeLo = lerp(0.66f, 0.24f, cloudCov);
            float nBase = skyFbm4(cloudPlaneUv);
            if (nBase * 0.70f + 0.282f > edgeLo)
            {
                float nDetail = skyFbm4(cloudPlaneUv * 2.35f + float2(4.7f, 9.2f));
                float cloudSignal = nBase * 0.70f + nDetail * 0.30f;
                if (cloudSignal > edgeLo)
                {
                    float edgeHi = min(0.94f, edgeLo + 0.24f);
                    float cloudDensity = smoothstep(edgeLo, edgeHi, cloudSignal);
                    float horizonFade = smoothstep(0.03f, 0.20f, viewDir.z);
                    cloudAlpha = cloudDensity * horizonFade * min(0.88f, cloudCov * 1.15f);
                    float sunHalf = saturate(cosTheta * 0.5f + 0.5f);
                    float sunLining = sunHalf * sunHalf * sunHalf;
                    float3 cloudLitBase = max(uEepCloudColorAndDensity.xyz, horizonCol * 0.65f);
                    float3 cloudShadowCol = lerp(lerp(zenithCol, horizonCol, 0.45f) * 0.85f, cloudLitBase * 0.70f, 0.60f);
                    float3 cloudLitCol = cloudLitBase * 1.18f + sunDiskCol * (0.14f * sunLining);
                    cloudCol = lerp(cloudShadowCol, cloudLitCol, saturate((cloudSignal - edgeLo) * 3.0f));
                }
            }
        }
        sky = lerp(sky, cloudCol, cloudAlpha);
        solarGlowAdd *= (1.0f - cloudAlpha * 0.85f);
    }

#ifdef FIREDODO_HDR_WORLD_RTV
    float3 skyBase = clamp(sky - solarGlowAdd, 0.0f, 5.0f);
    float3 hdrSky = firedodoSrgbToLinearRgb(skyBase) * skyHdrScale +
                    firedodoSrgbToLinearRgb(max(solarGlowAdd, 0.0f)) * skyHdrScale;
    return float4(firedodoSanitizeHdrRgb(hdrSky), 0.0f);
#else
    float3 mapped = pow(acesFilmic(sky), 1.0f / 2.2f);
#ifdef FIREDODO_SDR_WORLD_RTV
    return float4(firedodoSdrDecodeRgb(saturate(mapped)), 1.0f);
#else
    return float4(mapped, 1.0f);
#endif
#endif
}

struct VS3DIn
{
    float3 position : POSITION;
    float3 normal   : NORMAL;
    float2 uv       : TEXCOORD0;
    float4 color    : COLOR0;
#ifdef FIREDODO_SM66_BINDLESS
    uint   vertexId   : SV_VertexID;
    uint   instanceId : SV_InstanceID;
#endif
};

struct FaceSelectionVertex
{
    float4 positionCS : SV_Position;
    float2 uv : TEXCOORD0;
};

FaceSelectionVertex VSFaceSelectionMain(float3 position : POSITION, float2 uv : TEXCOORD0)
{
    FaceSelectionVertex output;
#ifdef FIREDODO_SM66_BINDLESS
    gFiredodoActiveDrawPacketIndex = uDrawPacketIndex;
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    const float4 localPos4 = float4(position, 1.0f);
    const float3 worldPos = firedodoWorldPosCamRel(pkt, localPos4);
    output.positionCS = mul(uUnjitteredViewProj, float4(worldPos, 1.0f));
    const bool revZ = isMainReverseZActive();
#else
    output.positionCS = mul(uModelViewProjection, float4(position, 1.0f));
    const bool revZ = kMainReverseZ;
#endif
    if (revZ) output.positionCS.z += 2.0e-7f * output.positionCS.w;
    else output.positionCS.z -= 2.0e-7f * output.positionCS.w;
    output.uv = uv;
    return output;
}

float4 PSFaceSelectionMain(FaceSelectionVertex input) : SV_Target0
{
#ifdef FIREDODO_SM66_BINDLESS
    gFiredodoActiveDrawPacketIndex = uDrawPacketIndex;
#endif
    const float4 marker = firedodoSampleAlbedoWrap(input.uv);
    return float4(marker.rgb, marker.a * 0.5f);
}

struct SelectionOutlineVertex
{
    float4 positionCS : SV_Position;
    float4 color : COLOR0;
};

SelectionOutlineVertex VSSelectionOutlineMain(float3 position : POSITION, float4 color : COLOR0)
{
    SelectionOutlineVertex output;
#ifdef FIREDODO_SM66_BINDLESS
    output.positionCS = mul(uUnjitteredViewProj, float4(position, 1.0f));
    const bool revZ = isMainReverseZActive();
#else
    output.positionCS = mul(uModelViewProjection, float4(position, 1.0f));
    const bool revZ = kMainReverseZ;
#endif
    // Pull the line slightly forward to keep coplanar edges visible without depth z-fighting.
    if (revZ) output.positionCS.z += 1.5e-5f * output.positionCS.w;
    else output.positionCS.z -= 1.5e-5f * output.positionCS.w;
    output.color = color;
    return output;
}

struct SelectionOutlineStrokeVertex
{
    float4 positionCS : SV_Position;
    float4 color : COLOR0;
    noperspective float edge : TEXCOORD0;
};

float mainNearClipDistance(float4 positionCS)
{
    return isMainReverseZActive() ? positionCS.w - positionCS.z : positionCS.z;
}
)") + std::string(R"(
[maxvertexcount(4)]
void GSSelectionOutlineMain(line SelectionOutlineVertex input[2],
    inout TriangleStream<SelectionOutlineStrokeVertex> stroke)
{
    SelectionOutlineVertex endpoints[2];
    endpoints[0] = input[0];
    endpoints[1] = input[1];
    if (max(mainNearClipDistance(endpoints[0].positionCS),
            mainNearClipDistance(endpoints[1].positionCS)) < 0.0f)
        return;

    const bool revZ = isMainReverseZActive();
    // Clip the center line at the near plane before measuring its width in pixels.
    [unroll]
    for (uint i = 0u; i < 2u; ++i)
    {
        const uint other = 1u - i;
        const float z = mainNearClipDistance(endpoints[i].positionCS);
        if (z < 0.0f)
        {
            const float t = z / (z - mainNearClipDistance(endpoints[other].positionCS));
            endpoints[i].positionCS = lerp(endpoints[i].positionCS, endpoints[other].positionCS, t);
            endpoints[i].positionCS.z = revZ ? endpoints[i].positionCS.w : 0.0f;
            endpoints[i].color = lerp(endpoints[i].color, endpoints[other].color, t);
        }
    }

    const float4 a = endpoints[0].positionCS;
    const float4 b = endpoints[1].positionCS;
    if (min(a.w, b.w) <= 0.0f)
        return;

    const float2 ndcPerPixel = uTexCoordScaleBias.xy;
    const float2 linePixels = (b.xy / b.w - a.xy / a.w) / ndcPerPixel;
    const float lengthSq = dot(linePixels, linePixels);
    if (lengthSq < 1.0e-4f || !isfinite(lengthSq))
        return;

    const float2 offset = float2(-linePixels.y, linePixels.x) * rsqrt(lengthSq) * ndcPerPixel * 2.5f;
    [unroll]
    for (uint vertexIndex = 0u; vertexIndex < 4u; ++vertexIndex)
    {
        SelectionOutlineStrokeVertex output;
        output.positionCS = endpoints[vertexIndex / 2u].positionCS;
        output.color = endpoints[vertexIndex / 2u].color;
        output.edge = (vertexIndex & 1u) ? 1.0f : -1.0f;
        output.positionCS.xy += offset * (output.edge * output.positionCS.w);
        stroke.Append(output);
    }
}

float4 PSSelectionOutlineMain(SelectionOutlineStrokeVertex input) : SV_Target0
{
    const float coverage = 1.0f - smoothstep(0.50f, 1.0f, abs(input.edge));
    return float4(input.color.rgb, input.color.a * coverage);
}

struct VS3DOut
{
    float4 positionCS   : SV_Position;
    float3 worldCamRel  : TEXCOORD0;
    float3 normalWS     : TEXCOORD1;
    float2 uv           : TEXCOORD2;
    float4 color        : COLOR0;
    float3 shadowPosCS  : TEXCOORD3;
#if defined(FIREDODO_PBR_ROLE_UV) || defined(FIREDODO_SM66_BINDLESS)
    float2 ormUv : TEXCOORD4;
    float2 emissiveUv : TEXCOORD5;
#endif
#ifdef FIREDODO_SM66_BINDLESS
    nointerpolation uint drawPktIdx : TEXCOORD6;
    nointerpolation uint lodDitherBits : TEXCOORD7;
    float4 tangentWS : TEXCOORD8;
    float clipDist : SV_ClipDistance0;
#endif
};

struct VSShadowPosOnlyIn
{
    float3 position : POSITION;
#ifdef FIREDODO_SM66_BINDLESS
    uint instanceId : SV_InstanceID;
#endif
};
)") + firedodo_d3d12_cutover::firedodoBuildWeatherTerrainSnowLiftHlsl("firedodoEvalTerrainSnowLiftMeters", "firedodoSamplerBankBase()", true) + std::string(R"(
float4 VSShadowMain(VSShadowPosOnlyIn input) : SV_Position
{
#ifdef FIREDODO_SM66_BINDLESS
    gFiredodoActiveDrawPacketIndex = uDrawPacketIndex + input.instanceId;
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    if (firedodoShouldCullBindlessShadowCaster(pkt))
    {
        return float4(2.0f, 2.0f, 2.0f, 1.0f);
    }
    const precise float4 localPos4 = float4(input.position, 1.0f);
    precise float3 worldPos = firedodoWorldPosCamRel(pkt, localPos4);
    const uint shLowMeta = (pkt.metaPacked.y & 0x007FFFFFu);
    const uint shMatFlags = (shLowMeta != 0u) ? shLowMeta : (((uint)(pkt.texCoordScaleBias.w + 0.5f)) & 0x007FFFFFu);
    if ((shMatFlags & 2048u) != 0u)
    {
        const float3 worldPosAbs = ((uPassModeAndFlags & 524288u) != 0u)
            ? (worldPos + uFrameCameraOriginAndTime.xyz)
            : worldPos;
        worldPos.z += firedodoEvalTerrainSnowLiftMeters(worldPosAbs);
    }
    return mul(uActiveShadowViewProj, float4(worldPos, 1.0f));
#else
    return mul(uModelViewProjection, float4(input.position, 1.0f));
#endif
}

struct VSShadowMaskOut
{
    float4 positionCS : SV_Position;
    float2 uv         : TEXCOORD0;
    float  vertAlpha  : TEXCOORD1;
#ifdef FIREDODO_SM66_BINDLESS
    nointerpolation uint drawPktIdx : TEXCOORD2;
#endif
};

VSShadowMaskOut VSShadowMaskMain(VS3DIn input)
{
    VSShadowMaskOut o;
#ifdef FIREDODO_SM66_BINDLESS
    uint resolvedShPktIdx = uDrawPacketIndex + input.instanceId;
    const bool isProxyMergedMat = ((gDrawPackets[resolvedShPktIdx].metaPacked.w & 0x80000000u) != 0u);
    if (isProxyMergedMat)
    {
        const uint matOff =
            (uint)(input.color.r * 255.0f + 0.5f) |
            ((uint)(input.color.g * 255.0f + 0.5f) << 8u);
        resolvedShPktIdx = uDrawPacketIndex + matOff;
    }
    gFiredodoActiveDrawPacketIndex = resolvedShPktIdx;
    o.drawPktIdx = gFiredodoActiveDrawPacketIndex;
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    if (firedodoShouldCullBindlessShadowCaster(pkt))
    {
        o.positionCS = float4(2.0f, 2.0f, 2.0f, 1.0f);
        o.uv = input.uv;
        o.vertAlpha = isProxyMergedMat ? 1.0f : input.color.a;
        return o;
    }
    const precise float4 localPos4 = float4(input.position, 1.0f);
    const precise float3 worldPos = firedodoWorldPosCamRel(pkt, localPos4);
    o.positionCS = mul(uActiveShadowViewProj, float4(worldPos, 1.0f));
    o.uv = firedodoApplyDrawTexMatrix2x3(pkt, input.uv);
    o.vertAlpha = isProxyMergedMat ? 1.0f : input.color.a;
#else
    o.positionCS = mul(uModelViewProjection, float4(input.position, 1.0f));
    o.uv = input.uv;
    o.vertAlpha = input.color.a;
#endif
    return o;
}

bool usesAuthoredPbrMask(uint matFlags)
{
#ifdef FIREDODO_SM66_BINDLESS
#ifdef FIREDODO_PBR_AUTHORED_MASK
    const bool enabled = true;
#else
    const bool enabled = ((uPassModeAndFlags & 512u) != 0u);
#endif
    return enabled && ((matFlags & 65536u) != 0u);
#elif defined(FIREDODO_PBR_AUTHORED_MASK)
    return (matFlags & 65536u) != 0u;
#else
    return false;
#endif
}

void PSShadowMaskMain(VSShadowMaskOut input)
{
#ifdef FIREDODO_SM66_BINDLESS
    gFiredodoActiveDrawPacketIndex = input.drawPktIdx;
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    firedodoApplyBayerDitherClip(input.positionCS.xy, pkt.metaPacked.y);
    uint shadowMatFlags = 0u;
    float shadowCutoffIn = 0.0f;
    bindlessResolveFlagsAndCutoff(pkt, shadowMatFlags, shadowCutoffIn);
    const float shFp16 = f16tof32((pkt.metaPacked.w >> 16u) & 0x7FFFu);
    if (shFp16 > 0.0f)
    {
        shadowCutoffIn = shFp16;
    }
    const uint ditherCov255 = (pkt.metaPacked.y >> 23u) & 0xFFu;
    const bool bayerActive = (ditherCov255 >= 1u && ditherCov255 <= 254u);
    const bool authoredMask = usesAuthoredPbrMask(shadowMatFlags);
    if (bayerActive && shadowCutoffIn <= 0.0f && !authoredMask && (shadowMatFlags & (16u | 256u | 512u)) == 0u)
    {
        return;
    }
    Texture2D<float4> shTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(pkt.srvHeapIndices.x, 32767u))];
    SamplerState shSamp = SamplerDescriptorHeap[NonUniformResourceIndex(firedodoSamplerBankBase() + (pkt.metaPacked.x & 7u))];
    float coarseShadowRelax = 0.0f;
    float sampleBias = 0.5f;
    if ((shadowMatFlags & 128u) == 0u)
    {
        // Single hardware LOD instruction replaces ddx/ddy + GetDimensions (TXQ) + 2x dot + log2.
        const float estShadowMip = shTex.CalculateLevelOfDetailUnclamped(shSamp, input.uv);
        coarseShadowRelax = saturate((estShadowMip - 0.75f) * 0.35f);
        sampleBias = lerp(-1.5f, 0.25f, saturate((estShadowMip - 1.5f) * 0.45f));
    }
    const float sampledAlpha = shTex.SampleBias(shSamp, input.uv, sampleBias).a;
    if (authoredMask)
    {
        precise float authoredAlpha = sampledAlpha * input.vertAlpha * pkt.baseColorFactor.a;
        const float authoredCutoff = (shadowCutoffIn >= 0.02f)
            ? lerp(shadowCutoffIn, min(shadowCutoffIn, max(0.28f, shadowCutoffIn * 0.60f)), coarseShadowRelax)
            : shadowCutoffIn;
        if (authoredAlpha < authoredCutoff) discard;
        return;
    }
    const float alpha = sampledAlpha * input.vertAlpha * pkt.baseColorFactor.a;
    const float cutoff = (shadowCutoffIn > 0.02f)
        ? lerp(shadowCutoffIn, min(shadowCutoffIn, max(0.28f, shadowCutoffIn * 0.60f)), coarseShadowRelax)
        : 0.25f;
    clip(alpha - cutoff);
#else
    const float2 shadowUvDx = ddx(input.uv);
    const float2 shadowUvDy = ddy(input.uv);
    const float2 shadowTexDims = firedodoGetAlbedoDimensions();
    const float2 shadowDxTex = shadowUvDx * shadowTexDims;
    const float2 shadowDyTex = shadowUvDy * shadowTexDims;
    const float estShadowMip = 0.5f * log2(max(max(dot(shadowDxTex, shadowDxTex), dot(shadowDyTex, shadowDyTex)), 1e-8f));
    const uint shadowMatFlags = (uint)(uTexCoordScaleBias.w + 0.5f);
    const float coarseShadowRelax = ((shadowMatFlags & 128u) == 0u) ? saturate((estShadowMip - 0.75f) * 0.35f) : 0.0f;
    const float foliageShadowMipBias = lerp(-1.5f, 0.25f, saturate((estShadowMip - 1.5f) * 0.45f));
#ifdef FIREDODO_PBR_AUTHORED_MASK
    if (usesAuthoredPbrMask(shadowMatFlags))
    {
        float authoredSampleAlpha = ((shadowMatFlags & 128u) != 0u)
            ? tAlbedoMap.SampleBias(sLinearWrap, input.uv, 0.5f).a
            : tAlbedoMap.SampleBias(sLinearWrap, input.uv, foliageShadowMipBias).a;
        // Round the product before the strict authored comparison, as in the GL mask shader.
        precise float authoredAlpha = authoredSampleAlpha * input.vertAlpha * uBaseColorFactor.a;
        const float authoredCutoff = (uTexCoordScaleBias.z >= 0.02f)
            ? lerp(uTexCoordScaleBias.z, min(uTexCoordScaleBias.z, max(0.28f, uTexCoordScaleBias.z * 0.60f)), coarseShadowRelax)
            : uTexCoordScaleBias.z;
        if (authoredAlpha < authoredCutoff) discard;
        return;
    }
#endif
    // Bias mip selection sharper in the shadow map so tilted foliage cards do not blur across cutoff on camera motion,
    // while filtering rigged hair strands (+0.5 mip) so sub-texel wisps do not blink across 3.52 cm shadow texels.
    float sampledAlpha = ((shadowMatFlags & 128u) != 0u)
        ? tAlbedoMap.SampleBias(sLinearWrap, input.uv, 0.5f).a
        : tAlbedoMap.SampleBias(sLinearWrap, input.uv, foliageShadowMipBias).a;
    float alpha = sampledAlpha * input.vertAlpha * uBaseColorFactor.a;
    float cutoff = (uTexCoordScaleBias.z > 0.02f)
        ? lerp(uTexCoordScaleBias.z, min(uTexCoordScaleBias.z, max(0.28f, uTexCoordScaleBias.z * 0.60f)), coarseShadowRelax)
        : 0.25f;
    clip(alpha - cutoff);
#endif
}
)") + std::string(R"(
VS3DOut VSLitMeshMain(VS3DIn input)
{
    VS3DOut o;
#ifdef FIREDODO_SM66_BINDLESS
    gFiredodoActiveDrawPacketIndex = uDrawPacketIndex + input.instanceId;
    const uint lodDitherBits = gFiredodoActiveDrawPacketIndex & 0xFF800000u;
    const uint baseDrawPktIdx = uDrawPacketIndex & 0x007FFFFFu;
    gFiredodoActiveDrawPacketIndex &= 0x007FFFFFu;
    const bool isProxyMergedMat = ((gDrawPackets[gFiredodoActiveDrawPacketIndex].metaPacked.w & 0x80000000u) != 0u);
    if (isProxyMergedMat)
    {
        const uint matOff =
            (uint)(input.color.r * 255.0f + 0.5f) |
            ((uint)(input.color.g * 255.0f + 0.5f) << 8u);
        gFiredodoActiveDrawPacketIndex = baseDrawPktIdx + matOff;
    }
    o.drawPktIdx = gFiredodoActiveDrawPacketIndex;
    o.lodDitherBits = lodDitherBits;
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    const uint passMode = (uPassModeAndFlags & 0xFFu);
    uint matFlags = 0u;
    float effAlphaCutoff = 0.0f;
    bindlessResolveFlagsAndCutoff(pkt, matFlags, effAlphaCutoff);

    precise float4 localPos4 = float4(input.position, 1.0f);
    precise float3 worldPos = firedodoWorldPosCamRel(pkt, localPos4);
    if ((matFlags & 2048u) != 0u)
    {
        const float3 worldPosAbs = ((uPassModeAndFlags & 524288u) != 0u)
            ? (worldPos + uFrameCameraOriginAndTime.xyz)
            : worldPos;
        worldPos.z += firedodoEvalTerrainSnowLiftMeters(worldPosAbs);
    }
    o.clipDist = 1.0f;
    if ((uPassModeAndFlags & 262144u) != 0u &&
        dot(uPlanarMirrorPlaneAndActive.xyz, uPlanarMirrorPlaneAndActive.xyz) > 0.25f)
    {
        o.clipDist = dot(uPlanarMirrorPlaneAndActive.xyz, worldPos) + uPlanarMirrorPlaneAndActive.w + 0.002f;
    }

    const uint debugMeta0 = (passMode != 2u) ? (pkt.metaPacked.x & (256u | 512u | 1024u)) : 0u;
    const float2 animUv = firedodoApplyDrawTexMatrix2x3(pkt, input.uv);
    if (passMode == 2u)
    {
        o.positionCS = firedodoShouldCullBindlessShadowCaster(pkt)
            ? float4(2.0f, 2.0f, 2.0f, 1.0f)
            : mul(uActiveShadowViewProj, float4(worldPos, 1.0f));
    }
    else if (debugMeta0 != 0u)
    {
        precise float4 posCS = mul(uUnjitteredViewProj, float4(worldPos, 1.0f));
        if (posCS.w > 0.25f)
        {
            const float wClamped = clamp(posCS.w, 0.5f, 80.0f);
            const float debugOverlayBias = 0.00008f / wClamped + 0.0000004f * wClamped;
            posCS.z = isMainReverseZActive()
                ? min(posCS.w, posCS.z + debugOverlayBias)
                : max(0.0f, posCS.z - debugOverlayBias);
        }
        o.positionCS = posCS;
        o.worldCamRel = worldPos;
        o.uv = animUv;
        o.ormUv = animUv;
        o.emissiveUv = animUv;
        o.color = isProxyMergedMat ? float4(1.0f, 1.0f, 1.0f, 1.0f) : input.color;
        o.normalWS = float3(0.0f, 0.0f, 1.0f);
        o.tangentWS = float4(0.0f, 0.0f, 0.0f, 0.0f);
        o.shadowPosCS = float3(0.0f, 0.0f, 0.0f);
        return o;
    }
    else
    {
        precise float4 basePosCS = mul(uUnjitteredViewProj, float4(worldPos, 1.0f));
        o.positionCS = applyBindlessClipDepthBias(basePosCS, matFlags, effAlphaCutoff, isMainReverseZActive());
    }

    const bool isGltfPbr = (matFlags & 32u) != 0u;
    const bool isUnlitFullbright = (matFlags & 0x00300000u) != 0u;
    o.worldCamRel = worldPos;
    o.uv = animUv;
    o.ormUv = o.uv;
    o.emissiveUv = o.uv;
    if ((matFlags & 262144u) != 0u && pkt.materialParams.w < 0.0f)
    {
        const uint index = (uint)(-pkt.materialParams.w - 1.0f) * 2u;
        o.ormUv = applyRoleUv(firedodoLoadRoleUvTransform(index), o.uv);
        o.emissiveUv = applyRoleUv(firedodoLoadRoleUvTransform(index + 1u), o.uv);
    }
    o.color = isProxyMergedMat ? float4(1.0f, 1.0f, 1.0f, 1.0f) : input.color;
    if (isUnlitFullbright)
    {
        o.normalWS = float3(0.0f, 0.0f, 1.0f);
        o.tangentWS = float4(0.0f, 0.0f, 0.0f, 0.0f);
        o.shadowPosCS = float3(0.0f, 0.0f, 0.0f);
        return o;
    }
    float3 nWS = float3(
        dot(pkt.worldRow0.xyz, input.normal),
        dot(pkt.worldRow1.xyz, input.normal),
        dot(pkt.worldRow2.xyz, input.normal));
    o.normalWS = nWS * rsqrt(max(dot(nWS, nWS), 1e-10f));
    o.tangentWS = float4(0.0f, 0.0f, 0.0f, 0.0f);
    const uint litArenaMode = (pkt.metaPacked.z >> 30u);
    if (passMode != 2u && litArenaMode >= 2u && (pkt.metaPacked.x & 4096u) == 0u)
    {
        const uint skinnedBaseVert = (pkt.metaPacked.z & 0x0FFFFFFFu);
        const uint packedTan = gPrevSkinnedPos[skinnedBaseVert + input.vertexId].w;
        float3 tLocal = float3(0.0f, 0.0f, 0.0f);
        float tSign = 0.0f;
        if (packedTan != 0u && firedodoLitDecodeOctTangent15x2(packedTan, tLocal, tSign))
        {
            const float3 tWS = float3(
                dot(pkt.worldRow0.xyz, tLocal),
                dot(pkt.worldRow1.xyz, tLocal),
                dot(pkt.worldRow2.xyz, tLocal));
            const float tLenSq = dot(tWS, tWS);
            if (tLenSq > 1e-10f && isfinite(tLenSq))
            {
                const float wDet = dot(cross(pkt.worldRow0.xyz, pkt.worldRow1.xyz), pkt.worldRow2.xyz);
                o.tangentWS = float4(tWS * rsqrt(tLenSq), (wDet < 0.0f) ? -tSign : tSign);
            }
        }
    }
    float3 L_vs = (uPbrSelectedLightAndClassicMode.w >= 0.0f &&
                   dot(uPbrSelectedWorldLightAndLightnormY.xyz, uPbrSelectedWorldLightAndLightnormY.xyz) > 1e-12f)
        ? normalize(uPbrSelectedWorldLightAndLightnormY.xyz)
        : uFrameSunDirAndIntensity.xyz;
    float3 sunFacingN = (dot(o.normalWS, L_vs) >= 0.0f) ? o.normalWS : -o.normalWS;
    float twoSidedFoliageCard = (!isGltfPbr && (matFlags & 128u) == 0u && (((matFlags & (16u | 16384u)) != 0u) || effAlphaCutoff > 0.001f))
        ? 1.0f
        : 0.0f;
    float3 shadowSamplePos = worldPos + lerp(sunFacingN * 0.025f + L_vs * 0.015f, L_vs * 0.020f, twoSidedFoliageCard);
    o.shadowPosCS = mul((float3x4)uShadowViewProj, float4(shadowSamplePos, 1.0f));
    return o;
#else
    float4 localPos4 = float4(input.position, 1.0f);
    float3 worldPos = mul((float3x4)uModelMatrix, localPos4);
    o.positionCS = mul(uModelViewProjection, localPos4);
    uint matFlags = (uint)(uTexCoordScaleBias.w + 0.5f);
    const bool isGltfPbr = (matFlags & 32u) != 0u;
    const bool isUnlitFullbright = (matFlags & 0x00300000u) != 0u;
    // glTF blend layers use geometric clip depth plus a sub-millimeter decal micro-tolerance for coplanar ground scatter.
    const bool isPbrAlphaBlend = (matFlags & (32u | 16u)) == (32u | 16u);
    if (isPbrAlphaBlend && (matFlags & 128u) == 0u && o.positionCS.w > 0.25f)
    {
        float wClamped = clamp(o.positionCS.w, 0.5f, 80.0f);
        const float pbrDecalBias = 0.00006f / wClamped + 0.0000003f * wClamped;
        o.positionCS.z = kMainReverseZ ? min(o.positionCS.w, o.positionCS.z + pbrDecalBias)
                                      : max(0.0f, o.positionCS.z - pbrDecalBias);
    }
    // Keep the complete draw on geometric clip depth where the pull could reach the near plane.
    const bool legacyNearGeometry = (matFlags & (524288u | 16u | 32u | 128u)) == (524288u | 16u);
    if (!legacyNearGeometry && !isGltfPbr && (matFlags & 128u) == 0u && o.positionCS.w > 0.25f && (((matFlags & 16u) != 0u) || uTexCoordScaleBias.z > 0.0f))
    {
        bool isAlphaBlend = ((matFlags & 16u) != 0u);
        float wClamped = clamp(o.positionCS.w, 0.5f, 80.0f);
        float zPullNear = isAlphaBlend ? 0.00006f : 0.00008f;
        float zPullFar = 0.0000003f;
        const float bias = zPullNear / wClamped + zPullFar * wClamped;
        o.positionCS.z = kMainReverseZ ? min(o.positionCS.w, o.positionCS.z + bias)
                                      : max(0.0f, o.positionCS.z - bias);
    }
    o.worldCamRel = worldPos;
    o.uv = input.uv;
#ifdef FIREDODO_PBR_ROLE_UV
    o.ormUv = o.uv;
    o.emissiveUv = o.uv;
    if ((matFlags & 262144u) != 0u && uMaterialParams.w < 0.0f)
    {
        const uint index = (uint)(-uMaterialParams.w - 1.0f) * 2u;
        o.ormUv = applyRoleUv(tRoleUvTransforms[index], o.uv);
        o.emissiveUv = applyRoleUv(tRoleUvTransforms[index + 1u], o.uv);
    }
#endif
    o.color = input.color;
    if (isUnlitFullbright)
    {
        o.normalWS = float3(0.0f, 0.0f, 1.0f);
        o.shadowPosCS = float3(0.0f, 0.0f, 0.0f);
        return o;
    }
    float3 nWS = mul((float3x3)uModelMatrix, input.normal);
    o.normalWS = nWS * rsqrt(max(dot(nWS, nWS), 1e-10f));
    float3 L_vs = (uPbrSelectedLightAndClassicMode.w >= 0.0f &&
                   dot(uPbrSelectedWorldLightAndLightnormY.xyz, uPbrSelectedWorldLightAndLightnormY.xyz) > 1e-12f)
        ? normalize(uPbrSelectedWorldLightAndLightnormY.xyz)
        : uSunDirAndIntensity.xyz;
    float3 sunFacingN = (dot(o.normalWS, L_vs) >= 0.0f) ? o.normalWS : -o.normalWS;
    float twoSidedFoliageCard = (!isGltfPbr && (matFlags & 128u) == 0u && (((matFlags & 16u) != 0u) || uTexCoordScaleBias.z > 0.001f))
        ? 1.0f
        : 0.0f;
    float3 shadowSamplePos = worldPos + lerp(sunFacingN * 0.025f + L_vs * 0.015f, L_vs * 0.020f, twoSidedFoliageCard);
    o.shadowPosCS = mul((float3x4)uShadowViewProj, float4(shadowSamplePos, 1.0f));
    return o;
#endif
}

float firedodoResolveShadowMapDim()
{
    if (uShadowParams.w >= 128.0f)
    {
        return uShadowParams.w;
    }
    if (uShadowParams.y > 1e-6f)
    {
        return clamp(floor(1.0f / uShadowParams.y + 0.5f), 128.0f, 8192.0f);
    }
    return 4096.0f;
}

static const float2 kFiredodoVogelDisk16[16] = {
    float2(+0.1767767f, +0.0000000f),
    float2(-0.2257722f, +0.2068258f),
    float2(+0.0345581f, -0.3937712f),
    float2(+0.2845712f, +0.3711728f),
    float2(-0.5222232f, -0.0923739f),
    float2(+0.4946954f, -0.3146847f),
    float2(-0.1654659f, +0.6155250f),
    float2(-0.3155615f, -0.6075944f),
    float2(+0.6846422f, +0.2500302f),
    float2(-0.7122561f, +0.2940090f),
    float2(+0.3433545f, -0.7337286f),
    float2(+0.2537302f, +0.8089320f),
    float2(-0.7647459f, -0.4431859f),
    float2(+0.8971340f, -0.1972324f),
    float2(-0.5475069f, +0.7787722f),
    float2(-0.1264868f, -0.9760897f)
};
)") + std::string(R"(
float firedodoSampleShadowBilinearCmp(float2 shadowUv, float shadowDim, int cascadeIdx, float refZ)
{
#ifdef FIREDODO_SM66_BINDLESS
    // R79 (Section 4 #6): Hardware 2x2 bilinear comparison PCF via SamplerComparisonState slot 6
    // (1 texture op instead of 4 manual .Load() calls).
    const uint shSlot = (uGlobalSrvSlots.x != 0u) ? min(uGlobalSrvSlots.x, 32767u) : 5u;
    Texture2DArray<float> shTex = ResourceDescriptorHeap[uSrvHeapFrameBase + shSlot];
    SamplerComparisonState sShadowCmp = SamplerDescriptorHeap[firedodoSamplerBankBase() + 6u];
    return shTex.SampleCmpLevelZero(sShadowCmp, float3(shadowUv, float(cascadeIdx)), refZ);
#else
    const float2 tc = shadowUv * shadowDim - 0.5f;
    const int2 baseTexel = int2(floor(tc));
    const int maxTexel = max(int(shadowDim) - 1, 0);
    const float2 fracTexel = saturate(tc - float2(baseTexel));
    const int2 p00 = clamp(baseTexel,              int2(0, 0), int2(maxTexel, maxTexel));
    const int2 p10 = clamp(baseTexel + int2(1, 0), int2(0, 0), int2(maxTexel, maxTexel));
    const int2 p01 = clamp(baseTexel + int2(0, 1), int2(0, 0), int2(maxTexel, maxTexel));
    const int2 p11 = clamp(baseTexel + int2(1, 1), int2(0, 0), int2(maxTexel, maxTexel));
    const float z00 = (refZ <= firedodoLoadShadowTexel(p00, cascadeIdx)) ? 1.0f : 0.0f;
    const float z10 = (refZ <= firedodoLoadShadowTexel(p10, cascadeIdx)) ? 1.0f : 0.0f;
    const float z01 = (refZ <= firedodoLoadShadowTexel(p01, cascadeIdx)) ? 1.0f : 0.0f;
    const float z11 = (refZ <= firedodoLoadShadowTexel(p11, cascadeIdx)) ? 1.0f : 0.0f;
    return lerp(lerp(z00, z10, fracTexel.x), lerp(z01, z11, fracTexel.x), fracTexel.y);
#endif
}
)") + std::string(R"(
float firedodoSampleShadowCascadePcf(
    float3 proj,
    int cascadeIdx,
    float NdotL,
    float extraReceiverBias,
    float shadowDim,
    bool applyOuterBorderFade,
    float2 screenPosXy = float2(0.0f, 0.0f))
{
    float2 shadowUv = float2(proj.x * 0.5f + 0.5f, 0.5f - proj.y * 0.5f);
    if (shadowUv.x < 0.002f || shadowUv.x > 0.998f ||
        shadowUv.y < 0.002f || shadowUv.y > 0.998f ||
        proj.z <= 0.0f || proj.z >= 1.0f)
    {
        return 1.0f;
    }
    float borderFade = 1.0f;
    if (applyOuterBorderFade)
    {
        float borderDist = min(min(shadowUv.x, 1.0f - shadowUv.x), min(shadowUv.y, 1.0f - shadowUv.y));
        borderFade = smoothstep(0.004f, 0.060f, borderDist);
    }
    float shadowStrength = saturate(uShadowParams.z) * borderFade;
    const float invShadowDim = rcp(max(shadowDim, 1.0f));
    const float cascadeInvRad = max(length(uCsmViewProj[cascadeIdx][0].xyz), 1e-4f);
    const float texelMeters = (2.0f * rcp(cascadeInvRad)) * invShadowDim;
    const float zScaleNdcPerMeter = max(length(uCsmViewProj[cascadeIdx][2].xyz), 1e-6f);
    // R79 (B5): World-meter texel-scaled depth bias eliminates 21-51cm C0 Peter-Panning,
    // and outer-cascade attenuation + per-cascade cap keeps distant C2/C3 shadows from vanishing.
    const float cBiasNorm = (cascadeIdx == 0) ? 1.0f
        : ((cascadeIdx == 1) ? 0.45f : ((cascadeIdx == 2) ? 0.44f : 0.40f));
    const float maxBiasMeters = (cascadeIdx == 0) ? 0.08f
        : ((cascadeIdx == 1) ? 0.14f : ((cascadeIdx == 2) ? 0.22f : 0.30f));
    const float rawBiasMeters = texelMeters * (0.75f + 1.50f * saturate(1.0f - NdotL)) * cBiasNorm + 0.004f;
    const float biasMeters = min(rawBiasMeters, maxBiasMeters);
    const float baseBiasNdc = clamp(biasMeters * zScaleNdcPerMeter, 0.00002f, 0.0025f);
    float bias = baseBiasNdc + extraReceiverBias * cBiasNorm;
#ifdef FIREDODO_SM66_BINDLESS
    if ((uPassModeAndFlags & 262144u) != 0u)
    {
        const float mirPcf = firedodoSampleShadowBilinearCmp(shadowUv, shadowDim, cascadeIdx, proj.z - bias);
        return lerp(1.0f, mirPcf, shadowStrength);
    }
#endif
#ifndef FIREDODO_ALPHA_PASS_ONLY
    if ((uPunctualAndWaveBCounts.w & 524288u) != 0u)
    {
        const float penumbraScale = clamp(uRtxShadowParams.x, 0.0f, 2.5f);

        float rTexels = 0.45f;
        if (penumbraScale > 0.01f)
        {
            if (cascadeIdx <= 1)
            {
                // R79 (B2) + R79b: Spatially coherent unrotated 8-tap world-space PCSS blocker search
                // (avoids per-pixel IGN variance in blocker depth/penumbra radius that DLSS-RR sharpens into shadow grain).
                const float maxPenumbraMeters = 0.010f + 0.045f * penumbraScale;
                const float searchTexels = clamp((maxPenumbraMeters * 1.15f) / max(texelMeters, 1e-4f), 1.5f, 5.5f);
                const float searchUv = searchTexels * invShadowDim;
                const int maxTexelB = max(int(shadowDim) - 1, 0);
                const float blockerRefZ = proj.z - bias;
                const float maxRtxRefZ = proj.z - (bias + min(5.0f * texelMeters * saturate(1.0f - NdotL) * 0.45f * zScaleNdcPerMeter, 0.0015f));
                float blockerSum = 0.0f;
                float blockerCnt = 0.0f;
                float fullOccCnt = 0.0f;
                [unroll]
                for (uint bi = 0u; bi < 8u; ++bi)
                {
                    const float2 vTap = kFiredodoVogelDisk16[bi * 2u];
                    const float2 bUv = clamp(shadowUv + vTap * searchUv, float2(0.001f, 0.001f), float2(0.999f, 0.999f));
                    const int2 bPx = clamp(int2(bUv * shadowDim), int2(0, 0), int2(maxTexelB, maxTexelB));
                    const float dOcc = firedodoLoadShadowTexel(bPx, cascadeIdx);
                    if (dOcc < blockerRefZ)
                    {
                        blockerSum += dOcc;
                        blockerCnt += 1.0f;
                        if (dOcc < maxRtxRefZ)
                        {
                            fullOccCnt += 1.0f;
                        }
                    }
                }
                if (blockerCnt <= 0.5f)
                {
                    if (firedodoSampleShadowBilinearCmp(shadowUv, shadowDim, cascadeIdx, blockerRefZ) >= 0.999f)
                    {
                        return 1.0f;
                    }
                    rTexels = 0.75f;
                }
                else if (fullOccCnt >= 7.5f &&
                         firedodoSampleShadowBilinearCmp(shadowUv, shadowDim, cascadeIdx, maxRtxRefZ) <= 0.001f)
                {
                    return 1.0f - shadowStrength;
                }
                else
                {
                    const float avgBlockerZ = blockerSum / blockerCnt;
                    const float blockerDistMeters = max(0.0f, (blockerRefZ - avgBlockerZ) / zScaleNdcPerMeter);
                    const float penumbraMeters = clamp(
                        0.004f + blockerDistMeters * (0.018f * penumbraScale),
                        0.004f,
                        maxPenumbraMeters);
                    rTexels = clamp(penumbraMeters / max(texelMeters, 1e-4f), 0.45f, 5.0f);
                }
            }
            else
            {
                const float farPenumbraMeters = 0.012f + 0.028f * penumbraScale;
                rTexels = clamp(farPenumbraMeters / max(texelMeters, 1e-4f), 0.50f, 3.0f);
            }
        }
        const float rUv = rTexels * invShadowDim;
        const float rtxBias = bias + min(rTexels * texelMeters * saturate(1.0f - NdotL) * 0.45f * zScaleNdcPerMeter, 0.0015f);
        const float rtxRefZ = proj.z - rtxBias;
        float accum = 0.0f;
        // R79b: 16-tap hardware 2x2 bilinear Vogel disk (overlapping footprints at rTexels <= 5.0 -> zero grain & zero banding under DLSS-RR/SR/TAA).
        [unroll]
        for (uint vi = 0u; vi < 16u; ++vi)
        {
            const float2 vTap = kFiredodoVogelDisk16[vi];
            const float2 tapUv = clamp(
                shadowUv + vTap * rUv,
                float2(0.001f, 0.001f),
                float2(0.999f, 0.999f));
            accum += firedodoSampleShadowBilinearCmp(tapUv, shadowDim, cascadeIdx, rtxRefZ);
        }
        const float rtxPcf = accum * (1.0f / 16.0f);
        return lerp(1.0f, rtxPcf, shadowStrength);
    }
#endif
    const float refZ = proj.z - bias;
#ifdef FIREDODO_SM66_BINDLESS
#ifdef FIREDODO_ALPHA_PASS_ONLY
    // On distant cascades (>=2) in forward alpha, a single hardware 2x2 bilinear comparison
    // sample already provides smooth filtered shadows while avoiding 4 extra shadow fetches/px.
    if (cascadeIdx >= 2)
    {
        const float pcfFar = firedodoSampleShadowBilinearCmp(shadowUv, shadowDim, cascadeIdx, refZ);
        return lerp(1.0f, pcfFar, shadowStrength);
    }
#endif
    const float2 dDiag = float2(0.75f * invShadowDim, 0.75f * invShadowDim);
    const float s11 = firedodoSampleShadowBilinearCmp(shadowUv, shadowDim, cascadeIdx, refZ);
    const float s00 = firedodoSampleShadowBilinearCmp(clamp(shadowUv + float2(-dDiag.x, -dDiag.y), 0.001f, 0.999f), shadowDim, cascadeIdx, refZ);
    const float s20 = firedodoSampleShadowBilinearCmp(clamp(shadowUv + float2( dDiag.x, -dDiag.y), 0.001f, 0.999f), shadowDim, cascadeIdx, refZ);
    const float s02 = firedodoSampleShadowBilinearCmp(clamp(shadowUv + float2(-dDiag.x,  dDiag.y), 0.001f, 0.999f), shadowDim, cascadeIdx, refZ);
    const float s22 = firedodoSampleShadowBilinearCmp(clamp(shadowUv + float2( dDiag.x,  dDiag.y), 0.001f, 0.999f), shadowDim, cascadeIdx, refZ);
    const float sum5 = s11 + s00 + s20 + s02 + s22;
    if (cascadeIdx < 2)
    {
        if (sum5 >= 4.999f)
        {
            return 1.0f;
        }
        if (sum5 <= 0.001f)
        {
            return 1.0f - shadowStrength;
        }
        const float s10 = firedodoSampleShadowBilinearCmp(clamp(shadowUv + float2(0.0f, -invShadowDim), 0.001f, 0.999f), shadowDim, cascadeIdx, refZ);
        const float s01 = firedodoSampleShadowBilinearCmp(clamp(shadowUv + float2(-invShadowDim, 0.0f), 0.001f, 0.999f), shadowDim, cascadeIdx, refZ);
        const float s21 = firedodoSampleShadowBilinearCmp(clamp(shadowUv + float2( invShadowDim, 0.0f), 0.001f, 0.999f), shadowDim, cascadeIdx, refZ);
        const float s12 = firedodoSampleShadowBilinearCmp(clamp(shadowUv + float2(0.0f,  invShadowDim), 0.001f, 0.999f), shadowDim, cascadeIdx, refZ);
        const float pcf9 = (sum5 + s10 + s01 + s21 + s12) * (1.0f / 9.0f);
        return lerp(1.0f, pcf9, shadowStrength);
    }
    const float pcf5 = sum5 * 0.2f;
    return lerp(1.0f, pcf5, shadowStrength);
#else
    float2 texelCoord = shadowUv * shadowDim - 0.5f;
    int2 baseTexel = int2(floor(texelCoord));
    int maxTexel = max(int(shadowDim) - 1, 0);
    int2 c0 = clamp(baseTexel + int2(-1, -1), int2(0, 0), int2(maxTexel, maxTexel));
    int2 c1 = clamp(baseTexel,                int2(0, 0), int2(maxTexel, maxTexel));
    int2 c2 = clamp(baseTexel + int2( 1,  1), int2(0, 0), int2(maxTexel, maxTexel));
    float s11 = (refZ <= firedodoLoadShadowTexel(c1, cascadeIdx)) ? 1.0f : 0.0f;
    float s00 = (refZ <= firedodoLoadShadowTexel(c0, cascadeIdx)) ? 1.0f : 0.0f;
    float s20 = (refZ <= firedodoLoadShadowTexel(int2(c2.x, c0.y), cascadeIdx)) ? 1.0f : 0.0f;
    float s02 = (refZ <= firedodoLoadShadowTexel(int2(c0.x, c2.y), cascadeIdx)) ? 1.0f : 0.0f;
    float s22 = (refZ <= firedodoLoadShadowTexel(c2, cascadeIdx)) ? 1.0f : 0.0f;
    float sum5 = s11 + s00 + s20 + s02 + s22;
    if (cascadeIdx <= 1)
    {
        if (sum5 >= 4.999f)
        {
            return 1.0f;
        }
        if (sum5 <= 0.001f)
        {
            return 1.0f - shadowStrength;
        }
    }
    float s10 = (refZ <= firedodoLoadShadowTexel(int2(c1.x, c0.y), cascadeIdx)) ? 1.0f : 0.0f;
    float s01 = (refZ <= firedodoLoadShadowTexel(int2(c0.x, c1.y), cascadeIdx)) ? 1.0f : 0.0f;
    float s21 = (refZ <= firedodoLoadShadowTexel(int2(c2.x, c1.y), cascadeIdx)) ? 1.0f : 0.0f;
    float s12 = (refZ <= firedodoLoadShadowTexel(int2(c1.x, c2.y), cascadeIdx)) ? 1.0f : 0.0f;
    float2 fracTexel = saturate(texelCoord - float2(baseTexel));
    float wx0 = 1.0f - fracTexel.x;
    float wx2 = fracTexel.x;
    float wy0 = 1.0f - fracTexel.y;
    float wy2 = fracTexel.y;
    float row0 = s00 * wx0 + s10 + s20 * wx2;
    float row1 = s01 * wx0 + s11 + s21 * wx2;
    float row2 = s02 * wx0 + s12 + s22 * wx2;
    float pcf = (row0 * wy0 + row1 + row2 * wy2) * 0.25f;
    return lerp(1.0f, pcf, shadowStrength);
#endif
}

float computeDirectionalShadowFactor(float3 proj, float NdotL, float extraReceiverBias = 0.0f, float2 screenPosXy = float2(0.0f, 0.0f))
{
    if (uShadowParams.x < 0.5f)
    {
        return 1.0f;
    }
    return firedodoSampleShadowCascadePcf(proj, 0, max(NdotL, 0.12f), extraReceiverBias, firedodoResolveShadowMapDim(), true, screenPosXy);
}
)") + std::string(R"(
float computeDirectionalShadowFactorCsm(
    float3 worldCamRel,
    float3 baseOffsetWS,
    float3 legacyProj,
    float NdotL,
    float extraReceiverBias = 0.0f,
    float2 screenPosXy = float2(0.0f, 0.0f),
    bool allowScreenShadowMask = false)
{
    if (uShadowParams.x < 0.5f || uShadowParams.z <= 1e-4f)
    {
        return 1.0f;
    }
    const float effNdotL = max(NdotL, 0.12f);
#if defined(FIREDODO_SM66_BINDLESS) && defined(FIREDODO_LIT_ZERO_WRITE)
    // R85 (DXR 6.2 + Screen-Space 16-tap PCSS): Zero-write prepass-matched opaque/masked pixels
    // read the unified full-res sun shadow visibility mask directly from slot 8230u (1 Load vs 16-32 taps).
    if (allowScreenShadowMask &&
        ((uPunctualAndWaveBCounts.w & 8388608u) != 0u) &&
        ((uPassModeAndFlags & 262144u) == 0u) &&
        ((uPassModeAndFlags & 0xFFu) < 2u))
    {
        Texture2D<float> ssShadowMaskTex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8230u];
        return saturate(ssShadowMaskTex.Load(int3(int2(screenPosXy), 0)));
    }
#endif
    if ((uPunctualAndWaveBCounts.w & 1u) == 0u)
    {
        return computeDirectionalShadowFactor(legacyProj, effNdotL, extraReceiverBias, screenPosXy);
    }
    const float maxShadowDist = (uCsmSplits.w > 20.0f) ? uCsmSplits.w : 220.0f;
    const float camDist = length(worldCamRel);
    if (camDist >= maxShadowDist)
    {
        return 1.0f;
    }
    const float shadowDim = firedodoResolveShadowMapDim();
    const float offsetScales[4] = { 0.65f, 0.85f, 1.40f, 2.00f };
    const float cascadeExtraBiases[4] = { 0.0f, 0.00004f, 0.00012f, 0.00022f };
    int sel = -1;
    float3 selProj = float3(0.0f, 0.0f, 0.0f);
    float selMaxHalf = 1.0f;
    [unroll]
    for (int ci = 0; ci < 4; ++ci)
    {
        if (sel < 0)
        {
            const float3 samplePos = worldCamRel + baseOffsetWS * offsetScales[ci];
            const float3 pr = mul((float3x4)uCsmViewProj[ci], float4(samplePos, 1.0f));
            const float2 uv = float2(pr.x * 0.5f + 0.5f, 0.5f - pr.y * 0.5f);
            const float mh = max(abs(uv.x - 0.5f), abs(uv.y - 0.5f));
            if ((mh < 0.480f) && (pr.z > 0.001f) && (pr.z < 0.999f))
            {
                sel = ci;
                selProj = pr;
                selMaxHalf = mh;
            }
        }
    }
    if (sel < 0)
    {
        return 1.0f;
    }
    float vis = firedodoSampleShadowCascadePcf(
        selProj,
        sel,
        effNdotL,
        extraReceiverBias + cascadeExtraBiases[sel],
        shadowDim,
        (sel == 3),
        screenPosXy);
    if (sel < 3 && selMaxHalf > 0.432f)
    {
        const int nextIdx = sel + 1;
        const float3 nextPos = worldCamRel + baseOffsetWS * offsetScales[nextIdx];
        const float3 nextProj = mul((float3x4)uCsmViewProj[nextIdx], float4(nextPos, 1.0f));
        const float2 nextUv = float2(nextProj.x * 0.5f + 0.5f, 0.5f - nextProj.y * 0.5f);
        const float nextMaxHalf = max(abs(nextUv.x - 0.5f), abs(nextUv.y - 0.5f));
        if (nextMaxHalf < 0.495f && nextProj.z > 0.001f && nextProj.z < 0.999f)
        {
            float visNext = firedodoSampleShadowCascadePcf(
                nextProj,
                nextIdx,
                effNdotL,
                extraReceiverBias + cascadeExtraBiases[nextIdx],
                shadowDim,
                (nextIdx == 3),
                screenPosXy);
            float blendT = smoothstep(0.432f, 0.480f, selMaxHalf);
            vis = lerp(vis, visNext, blendT);
        }
    }
    float farFade = smoothstep(maxShadowDist, maxShadowDist * 0.92f, camDist);
    return lerp(1.0f, vis, farFade);
}

// Phase 2: Physical skin/cartilage thickness (ears, nostrils, fingers) in metres from Cascade-0 CSM depth
// difference (pr.z - dEntry) / zScaleNdcPerMeter. Returns 0 when front-lit, blocked by thick geometry
// (> 4.2 cm, e.g. skull/torso/walls), or outside Cascade 0.
float computeDirectionalSkinThicknessCsm(
    float3 worldCamRel,
    float3 geomN,
    float3 L,
    float skinCurvature)
{
    if (dot(geomN, L) >= 0.08f || skinCurvature < 0.30f)
    {
        return 0.0f;
    }
    if (uShadowParams.z <= 0.01f || (uPunctualAndWaveBCounts.w & 1u) == 0u)
    {
        return (skinCurvature > 0.55f)
            ? lerp(0.040f, 0.0085f, smoothstep(0.55f, 0.95f, skinCurvature))
            : 0.0f;
    }
    const float3 samplePos = worldCamRel - geomN * 0.003f;
    const float3 pr = mul((float3x4)uCsmViewProj[0], float4(samplePos, 1.0f));
    const float2 uv = float2(pr.x * 0.5f + 0.5f, 0.5f - pr.y * 0.5f);
    if (uv.x < 0.004f || uv.x > 0.996f || uv.y < 0.004f || uv.y > 0.996f ||
        pr.z <= 0.001f || pr.z >= 0.999f)
    {
        return 0.0f;
    }
    const float shadowDim = firedodoResolveShadowMapDim();
    const float2 tc = uv * shadowDim - 0.5f;
    const int2 baseTexel = int2(floor(tc));
    const int maxTexel = max(int(shadowDim) - 1, 0);
    const float2 f = saturate(tc - float2(baseTexel));
    const float d00 = firedodoLoadShadowTexel(clamp(baseTexel,              int2(0, 0), int2(maxTexel, maxTexel)), 0);
    const float d10 = firedodoLoadShadowTexel(clamp(baseTexel + int2(1, 0), int2(0, 0), int2(maxTexel, maxTexel)), 0);
    const float d01 = firedodoLoadShadowTexel(clamp(baseTexel + int2(0, 1), int2(0, 0), int2(maxTexel, maxTexel)), 0);
    const float d11 = firedodoLoadShadowTexel(clamp(baseTexel + int2(1, 1), int2(0, 0), int2(maxTexel, maxTexel)), 0);
    const float dEntry = lerp(lerp(d00, d10, f.x), lerp(d01, d11, f.x), f.y);
    const float zScaleNdcPerMeter = max(length(uCsmViewProj[0][2].xyz), 1e-6f);
    const float rawThickM = (pr.z - dEntry) * rcp(zScaleNdcPerMeter);
    if (rawThickM <= 0.002f || rawThickM >= 0.042f)
    {
        return 0.0f;
    }
    return max(rawThickM - 0.0015f, 0.0035f);
}
)") + std::string(R"(
)") + std::string(R"(
void firedodoPbrPunctual(
    float3 dc, float3 sc, float perceptualRoughness,
    float3 n, float3 v, float3 l,
    out float nl, out float3 diff, out float3 spec)
{
    float rough = max(perceptualRoughness, 8.0f / 255.0f);
    float a = rough * rough;
    float a2 = a * a;
    float3 hv = l + v;
    float3 h = dot(hv, hv) > 1e-20f ? normalize(hv) : n;
    nl = clamp(dot(n, l), 0.001f, 1.0f);
    float nv = clamp(abs(dot(n, v)), 0.001f, 1.0f);
    float nh = saturate(dot(n, h));
    float vh = saturate(dot(v, h));
    float r90 = saturate(max(sc.r, max(sc.g, sc.b)) * 25.0f);
    float3 F = sc + (r90 - sc) * pow(1.0f - vh, 5.0f);
    float G = (2.0f * nl / (nl + sqrt(a2 + (1.0f - a2) * nl * nl))) *
              (2.0f * nv / (nv + sqrt(a2 + (1.0f - a2) * nv * nv)));
    float f = (nh * a2 - nh) * nh + 1.0f;
    float D = a2 / (3.141592653589793f * f * f);
    diff = (1.0f - F) * dc / 3.141592653589793f;
    spec = F * G * D / (4.0f * nl * nv);
}

// R79 (A6): Unit quaternion rotation helper for oriented box reflection probes.
float3 firedodoQuatRotate(float4 q, float3 v)
{
    const float3 t = 2.0f * cross(q.xyz, v);
    return v + q.w * t + cross(q.xyz, t);
}

#ifdef FIREDODO_SM66_BINDLESS
struct FiredodoGpuPunctualLight
{
    float4 posCamRelAndRadius;
    float4 colorLinearAndFalloff;
    float4 spotDirAndCosCutoff;
    float4 projParams;
    row_major float4x4 worldCamRelToProjUvClip;
};

struct FiredodoGpuTerrainRegionMaterial
{
    uint4  albedoSrvSlots;
    uint4  normalSrvSlots;
    uint4  ormSrvSlots;
    uint4  layerFlags;
    float4 uvScaleOffset[4];
    float4 baseColorFactor[4];
    float4 roughnessFactors;
    float4 metallicFactors;
    float4 normalScales;
    float4 regionParams;
};

float3 firedodoEvalProbeParallaxDir(float3 relPos, float3 dir, float pRadius, float3 pExt, bool isBox, float4 invQuat)
{
    if (isBox)
    {
        const float3 lRel = firedodoQuatRotate(invQuat, relPos);
        const float3 lDir = firedodoQuatRotate(invQuat, dir);
        float3 effExt = max(pExt, abs(lRel) + float3(0.08f, 0.08f, 0.08f));
        float3 invRay = float3(
            (abs(lDir.x) > 1e-5f) ? (1.0f / lDir.x) : 1e5f,
            (abs(lDir.y) > 1e-5f) ? (1.0f / lDir.y) : 1e5f,
            (abs(lDir.z) > 1e-5f) ? (1.0f / lDir.z) : 1e5f);
        float3 clampedRel = clamp(lRel, -effExt * 0.995f, effExt * 0.995f);
        float3 t1 = (-effExt - clampedRel) * invRay;
        float3 t2 = ( effExt - clampedRel) * invRay;
        float3 tMax3 = max(t1, t2);
        float tExit = max(0.001f, min(tMax3.x, min(tMax3.y, tMax3.z)));
        const float3 localHit = clampedRel + lDir * tExit;
        return firedodoQuatRotate(float4(-invQuat.xyz, invQuat.w), localHit);
    }
    float3 normOff = relPos / max(pRadius, 0.1f);
    float offSq = min(dot(normOff, normOff), 0.98f);
    float proj = dot(normOff, dir);
    float sphereExit = sqrt(max(0.0f, proj * proj + 1.0f - offSq)) - proj;
    return normOff + dir * sphereExit;
}

struct FiredodoGpuLocalProbeMeta
{
    float4 posAndRadius;
    float4 extentsAndAmbiance;
    float4 invQuat;
    float4 mipAndFlags;
};

float firedodoEvaluateBindlessMultiProbes(
    float3 worldCamRel,
    float3 R_ibl,
    float3 irrN,
    float roughness,
    float probeAmbScale,
    bool allowIrradiance,
    float3 amblitFallback,
    float underRoof,
    inout float3 iblRadiance,
    inout float3 irradiance,
    bool allowRadiance = true)
{
    const uint mpCount = min(uPunctualAndWaveBCounts.z, 16u);
    if (mpCount == 0u || (!allowRadiance && !allowIrradiance))
    {
        return 0.0f;
    }
    SamplerState sClampUnbiased = SamplerDescriptorHeap[firedodoSamplerBankBase() + 8u];
    TextureCubeArray<float4> radCubeArr = ResourceDescriptorHeap[uSrvHeapFrameBase + 8218u];
    StructuredBuffer<FiredodoGpuLocalProbeMeta> probeMetaBuf = ResourceDescriptorHeap[uSrvHeapFrameBase + 8219u];
    TextureCubeArray<float4> irrCubeArr = ResourceDescriptorHeap[uSrvHeapFrameBase + 8222u];
    float3 accumRad = float3(0.0f, 0.0f, 0.0f);
    float  accumRadW = 0.0f;
    float3 accumIrr = float3(0.0f, 0.0f, 0.0f);
    float  accumIrrW = 0.0f;
    [loop]
    for (uint pi = 0u; pi < mpCount; ++pi)
    {
        const float4 pPosRad = probeMetaBuf[pi].posAndRadius;
        const float3 pCenter = pPosRad.xyz;
        const float pRadius = pPosRad.w;
        if (pRadius <= 0.05f || !isfinite(pRadius))
        {
            continue;
        }
        const float3 relPos = worldCamRel - pCenter;
        const float relDistSq = dot(relPos, relPos);
        // Fast 16B bounding-sphere reject before loading remaining 48B probe metadata & rotating by invQuat.
        if (relDistSq >= (pRadius * pRadius * 3.6f))
        {
            continue;
        }
        const FiredodoGpuLocalProbeMeta pm = probeMetaBuf[pi];
        const float3 pExt = max(pm.extentsAndAmbiance.xyz, float3(0.15f, 0.15f, 0.15f));
        const bool isBox = (pm.extentsAndAmbiance.w >= 50.0f);
        const float4 pInvQuat = pm.invQuat;
        float normDist = 2.0f;
        if (isBox)
        {
            const float3 lRel = firedodoQuatRotate(pInvQuat, relPos);
            float3 q = abs(lRel) / pExt;
            normDist = max(q.x, max(q.y, q.z));
        }
        else
        {
            if (relDistSq >= pRadius * pRadius)
            {
                continue;
            }
            normDist = sqrt(relDistSq) / pRadius;
        }
        // R79 (A6): Tight oriented box containment matching authored SL probe volumes without 1.5x wall bleed.
        const bool facesIntoRoomProbe = isBox && (dot(-relPos, irrN) > 0.05f);
        const float innerNormDist = isBox ? 0.85f : 0.62f;
        const float maxNormDist = isBox ? (facesIntoRoomProbe ? 1.08f : 1.02f) : 1.0f;
        if (normDist >= maxNormDist)
        {
            continue;
        }
        const float w = 1.0f - smoothstep(innerNormDist, maxNormDist, normDist);
        if (w <= 1e-4f)
        {
            continue;
        }
        const float4 mipFlags = pm.mipAndFlags;
        if (allowRadiance && mipFlags.z > 0.5f && dot(R_ibl, R_ibl) > 1e-8f)
        {
            const float3 ray = normalize(R_ibl);
            const float3 radDir = firedodoEvalProbeParallaxDir(relPos, ray, pRadius, pExt, isBox, pInvQuat);
            const float lod = roughness * max(0.0f, mipFlags.x);
            const float3 sampRad = max(0.0f, radCubeArr.SampleLevel(sClampUnbiased, float4(radDir, float(pi)), lod).rgb);
            accumRad += sampRad * w;
            accumRadW += w;
        }
        if (allowIrradiance && mipFlags.y > 0.5f)
        {
            const float3 irrDir = firedodoEvalProbeParallaxDir(relPos, irrN, pRadius, pExt, isBox, pInvQuat);
            const float effAmb = (mipFlags.w > 0.0f) ? mipFlags.w : probeAmbScale;
            const float3 sampIrr = max(0.0f, irrCubeArr.SampleLevel(sClampUnbiased, float4(irrDir, float(pi)), 0.0f).rgb) * max(effAmb, 0.0f);
            const float3 targetIrr = lerp(amblitFallback, sampIrr, saturate(max(effAmb, probeAmbScale)));
            accumIrr += targetIrr * (w * firedodoLightUnderRoof(underRoof, pCenter + uCameraOriginAndTime.xyz));
            accumIrrW += w;
        }
    }
    if (accumRadW > 1e-4f)
    {
        iblRadiance = lerp(iblRadiance, accumRad / accumRadW, saturate(accumRadW));
    }
    if (accumIrrW > 1e-4f)
    {
        irradiance = lerp(irradiance, accumIrr / accumIrrW, saturate(accumIrrW));
    }
    return saturate(allowRadiance ? accumRadW : accumIrrW);
}
)") + std::string(R"(
bool firedodoSamplePlanarHeroMirror(
    float3 worldCamRel,
    float3 geomN,
    float3 N,
    float roughness,
    uint matFlags,
    bool isTerrainMat,
    out float3 outMirrorLinearRgb,
    out float outMirrorBlend)
{
    outMirrorLinearRgb = float3(0.0f, 0.0f, 0.0f);
    outMirrorBlend = 0.0f;
    const bool mirrorActive = ((uPassModeAndFlags & 262144u) == 0u) && ((uPlanarMirrorParams.x > 0.5f) || ((uPunctualAndWaveBCounts.w & 16u) != 0u));
    if (!mirrorActive || isTerrainMat)
    {
        return false;
    }
    const float maxMirrorRough = 0.40f;
    if (roughness >= maxMirrorRough)
    {
        return false;
    }
    const bool explicitReceiver = ((matFlags & 0x00400000u) != 0u) && ((matFlags & 128u) == 0u);
    if (!explicitReceiver)
    {
        return false;
    }
    const bool hasPlanarPlane = (dot(uPlanarMirrorPlaneAndActive.xyz, uPlanarMirrorPlaneAndActive.xyz) > 0.5f);
    if (hasPlanarPlane)
    {
        const float planeDist = abs(dot(uPlanarMirrorPlaneAndActive.xyz, worldCamRel) + uPlanarMirrorPlaneAndActive.w);
        const float planeAlign = dot(geomN, normalize(uPlanarMirrorPlaneAndActive.xyz));
        if (planeDist > 0.48f || planeAlign <= 0.65f)
        {
            return false;
        }
    }
    const float4 mirrorClip = mul(uPlanarMirrorViewProj, float4(worldCamRel, 1.0f));
    if (mirrorClip.w <= 1e-4f)
    {
        return false;
    }
    const float2 baseUv = float2(mirrorClip.x / mirrorClip.w * 0.5f + 0.5f, 0.5f - mirrorClip.y / mirrorClip.w * 0.5f);
    const float3 deltaN = N - geomN;
    const float2 mirrorUv = baseUv + deltaN.xy * (0.06f * saturate(1.0f - roughness * 2.0f));
    if (mirrorUv.x <= 0.002f || mirrorUv.x >= 0.998f || mirrorUv.y <= 0.002f || mirrorUv.y >= 0.998f)
    {
        return false;
    }
    const float edgeDist = min(min(mirrorUv.x, 1.0f - mirrorUv.x), min(mirrorUv.y, 1.0f - mirrorUv.y));
    const float mirrorBumpiness = saturate(length(deltaN) * 8.0f + roughness * 2.5f);
    const float edgeFade = lerp(1.0f, smoothstep(0.002f, 0.045f, edgeDist), mirrorBumpiness);
    const float roughFade = 1.0f - smoothstep(0.16f, maxMirrorRough, roughness);
    const float strength = clamp(uPlanarMirrorParams.z, 0.0f, 4.0f);
    const float radScale = max(strength, 1.0f);
    outMirrorBlend = saturate(edgeFade * roughFade * strength);
    if (outMirrorBlend <= 1e-4f)
    {
        return false;
    }
    const uint mirrorSlot = (uPlanarMirrorParams.y >= 1.0f) ? min(uint(uPlanarMirrorParams.y + 0.5f), 32767u) : 8217u;
    Texture2D<float4> mirrorTex = ResourceDescriptorHeap[uSrvHeapFrameBase + mirrorSlot];
    SamplerState sClampUnbiased = SamplerDescriptorHeap[firedodoSamplerBankBase() + 8u];
    if (roughness > 0.025f)
    {
        const float rBlur = roughness * 0.010f;
        const float3 c0 = mirrorTex.SampleLevel(sClampUnbiased, clamp(mirrorUv + float2( rBlur,  rBlur * 0.5f), 0.002f, 0.998f), 0.0f).rgb;
        const float3 c1 = mirrorTex.SampleLevel(sClampUnbiased, clamp(mirrorUv + float2(-rBlur * 0.5f,  rBlur), 0.002f, 0.998f), 0.0f).rgb;
        const float3 c2 = mirrorTex.SampleLevel(sClampUnbiased, clamp(mirrorUv + float2(-rBlur, -rBlur * 0.5f), 0.002f, 0.998f), 0.0f).rgb;
        const float3 c3 = mirrorTex.SampleLevel(sClampUnbiased, clamp(mirrorUv + float2( rBlur * 0.5f, -rBlur), 0.002f, 0.998f), 0.0f).rgb;
        outMirrorLinearRgb = max(0.25f * (c0 + c1 + c2 + c3), 0.0f) * radScale;
    }
    else
    {
        outMirrorLinearRgb = max(mirrorTex.SampleLevel(sClampUnbiased, mirrorUv, 0.0f).rgb, 0.0f) * radScale;
    }
    return true;
}

float3 firedodoReadAirLightLampShare(float4 uvPlaceTrust, float3 n);

float3 firedodoEvaluateBindlessPunctualLightsEx(
    float3 posCamRel,
    float3 N,
    float3 V,
    float3 linearAlbedo,
    float3 linearSpecTint,
    float roughness,
    float metallic,
    bool useGltfPbrBrdf,
    bool isTwoSidedCard,
    bool sssAllowSkin,
    bool sssAllowFoliage,
    bool scatteringOnly,
    uint skinClass,
    float skinGloss,
    float3 skinGlossN,
    float skinGlossVar,
    float3 lampShare, // of the lamps without a shadow map of their own
    float twoSidedWeight,
    float hairAnisoStrength,
    float3 hairTangent,
    float hairStrandShift,
    float skinSheenWeight,
    float skinCurvature,
    float3 skinGeomN,
    float4 airLampUvPlaceTrust,
    float4 fragPosCS,
    float eyeGloss,
    float eyeGlossVar,
    out float3 outSkinDirectSpec
#ifdef FIREDODO_FUR_SHELL_PASS
    , float furSheenStrength,
    float furHeightH,
    float furSheenRough,
    float3 furSheenAlbedo
#endif
)
{
    outSkinDirectSpec = float3(0.0f, 0.0f, 0.0f);
    const uint lightCount = min(uPunctualAndWaveBCounts.x, 512u);
    if (lightCount == 0u)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const bool sssPunctualActive =
        ((uPunctualAndWaveBCounts.w & 2097152u) != 0u) &&
        ((sssAllowSkin && skinClass < 2u) || sssAllowFoliage);
    StructuredBuffer<FiredodoGpuPunctualLight> gPunctualLights = ResourceDescriptorHeap[uSrvHeapFrameBase + 8212u];
    SamplerState sClampUnbiased = SamplerDescriptorHeap[firedodoSamplerBankBase() + 8u];

    const bool isPlanarMirrorPass = ((uPassModeAndFlags & 262144u) != 0u);
    bool useClusteredLoop =
        ((uPunctualAndWaveBCounts.w & 131072u) != 0u) &&
        !isPlanarMirrorPass;
    uint clusterOffset = 0u;
    uint iterCount = isPlanarMirrorPass ? min(lightCount, 12u) : min(lightCount, 128u);
    if (useClusteredLoop)
    {
        float2 cUv = float2(-1.0f, -1.0f);
        float cClipW = 0.0f;
        if (fragPosCS.w > 1e-6f && uViewportAndNearZ.x > 1.0f && uViewportAndNearZ.y > 1.0f)
        {
            cUv = fragPosCS.xy * rcp(uViewportAndNearZ.xy);
            cClipW = rcp(fragPosCS.w);
        }
        else
        {
            const float4 cClip = mul(uMainViewProj, float4(posCamRel, 1.0f));
            if (cClip.w > 1e-4f)
            {
                const float2 cNdc = cClip.xy * rcp(cClip.w);
                cUv = float2(0.5f + 0.5f * cNdc.x, 0.5f - 0.5f * cNdc.y);
                cClipW = cClip.w;
            }
        }
        if (cClipW > 1e-4f && cUv.x >= -0.02f && cUv.x <= 1.02f && cUv.y >= -0.02f && cUv.y <= 1.02f)
        {
            const uint tx = min(uint(max(floor(saturate(cUv.x) * 16.0f), 0.0f)), 15u);
            const uint ty = min(uint(max(floor(saturate(cUv.y) * 9.0f), 0.0f)), 8u);
            const float cNear = max(uClusteredAndSpecularAaParams.x, 0.01f);
            const float cFar = max(uClusteredAndSpecularAaParams.y, cNear + 1.0f);
            const float logZ = log2(max(cClipW, cNear) / cNear) / max(log2(cFar / cNear), 1e-4f);
            const uint tz = min(uint(max(floor(saturate(logZ) * 24.0f), 0.0f)), 23u);
            const uint clusterIdx = (tz * 9u + ty) * 16u + tx;
            StructuredBuffer<uint2> gClusterLightGrid = ResourceDescriptorHeap[uSrvHeapFrameBase + 8233u];
            const uint2 gridEntry = gClusterLightGrid[clusterIdx];
            clusterOffset = gridEntry.x;
            iterCount = min(gridEntry.y, 128u);
            if (iterCount == 0u)
            {
                return float3(0.0f, 0.0f, 0.0f);
            }
        }
        else
        {
            useClusteredLoop = false;
        }
    }

    const float3 dc = linearAlbedo * 0.96f * (1.0f - metallic);
    const float3 sc = lerp(float3(0.04f, 0.04f, 0.04f), linearAlbedo, metallic);
    const float bpGloss = saturate(1.0f - roughness);
    float3 totalLit = float3(0.0f, 0.0f, 0.0f);
    bool lampShareEvaluated = (airLampUvPlaceTrust.w <= 0.0f);
    StructuredBuffer<uint> gClusterLightIndex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8234u];

    [loop]
    for (uint idx = 0u; idx < iterCount; ++idx)
    {
        const uint li = useClusteredLoop ? gClusterLightIndex[clusterOffset + idx] : idx;
        if (li >= lightCount)
        {
            continue;
        }
        const float4 posRad = gPunctualLights[li].posCamRelAndRadius;
        const float radius = posRad.w;
        if (radius <= 1e-4f)
        {
            continue;
        }
        const float3 toLight = posRad.xyz - posCamRel;
        const float distSq = dot(toLight, toLight);
        const float radiusSq = radius * radius;
        if (distSq >= radiusSq)
        {
            continue;
        }
        const float unnormNdotL = dot(N, toLight);
        const float4 projParams = gPunctualLights[li].projParams;
        const uint projCode = uint(max(projParams.w, 0.0f) + 0.5f);
        const bool isProjector = ((projCode & 1u) != 0u);
        const uint projShadowSlicePlus1 = (projCode >> 1u) & 3u;
        if (!isTwoSidedCard && !sssPunctualActive && unnormNdotL <= 0.0f && (!isProjector || projParams.y <= 1e-4f))
        {
            continue;
        }
        const float4 colorFalloff = gPunctualLights[li].colorLinearAndFalloff;
        const float invDist = rsqrt(max(distSq, 1e-6f));
        const float dist = distSq * invDist;
        const float dNorm = saturate(dist * rcp(max(radius, 1e-4f)));
        const float d2 = dNorm * dNorm;
        const float edgeWin = saturate(1.0f - d2 * d2);
        const float falloffEff = clamp(colorFalloff.w, 0.0f, 4.0f);
        const float baseAtten = 1.0f - saturate((dNorm + falloffEff) * rcp(1.0f + falloffEff));
        const float distAtten = (baseAtten * baseAtten) * (edgeWin * edgeWin) * 2.0f;
        const float maxLightRgb = max(colorFalloff.x, max(colorFalloff.y, colorFalloff.z));
        if (distAtten * maxLightRgb <= 1e-4f)
        {
            continue;
        }
        const float3 L_p = toLight * invDist;
)") + std::string(R"(
        float3 cookieRgb = float3(1.0f, 1.0f, 1.0f);
        float coneAtten = 1.0f;
        float projAmbiance = 0.0f;
        float4 projClip = float4(0.0f, 0.0f, 0.0f, 0.0f);
        if (isProjector || (projShadowSlicePlus1 > 0u))
        {
            projClip = mul(gPunctualLights[li].worldCamRelToProjUvClip, float4(posCamRel, 1.0f));
        }
        if (isProjector)
        {
            const float3 spotDirN = normalize(gPunctualLights[li].spotDirAndCosCutoff.xyz);
            if (projClip.w <= 1e-5f || dot(-L_p, spotDirN) <= 0.0f)
            {
                continue;
            }
            const float2 projUv = projClip.xy * rcp(projClip.w);
            if (projUv.x <= 0.0f || projUv.x >= 1.0f || projUv.y <= 0.0f || projUv.y >= 1.0f)
            {
                continue;
            }
            const float2 border2 = min(projUv, 1.0f - projUv);
            coneAtten = smoothstep(0.0f, 0.025f, min(border2.x, border2.y));
            const uint cookieSlot = uint(max(projParams.x, 0.0f) + 0.5f);
            if (cookieSlot > 0u)
            {
                Texture2D<float4> cookieTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(cookieSlot, 32767u))];
                const float focusMip = saturate((dist - projParams.z) / max(radius, 0.1f)) * 5.0f;
                const float4 cookieSample = cookieTex.SampleLevel(sClampUnbiased, projUv, focusMip);
                cookieRgb = firedodoSrgbToLinearRgb(saturate(cookieSample.rgb)) * cookieSample.a;
            }
            else
            {
                const float4 spotDirCut = gPunctualLights[li].spotDirAndCosCutoff;
                if (spotDirCut.w > -0.99f)
                {
                    const float cosTheta = dot(-L_p, normalize(spotDirCut.xyz));
                    if (cosTheta <= spotDirCut.w)
                    {
                        continue;
                    }
                    const float softSpan = max(0.02f, (1.0f - spotDirCut.w) * clamp(0.35f - projParams.z * 0.05f, 0.06f, 0.45f));
                    coneAtten *= smoothstep(spotDirCut.w, min(1.0f, spotDirCut.w + softSpan), cosTheta);
                }
            }
            projAmbiance = saturate(projParams.y);
        }
        else
        {
            const float4 spotDirCut = gPunctualLights[li].spotDirAndCosCutoff;
            if (spotDirCut.w > -0.99f)
            {
                const float cosTheta = dot(-L_p, normalize(spotDirCut.xyz));
                if (cosTheta <= spotDirCut.w)
                {
                    continue;
                }
                const float softSpan = max(0.025f, (1.0f - spotDirCut.w) * 0.28f);
                coneAtten = smoothstep(spotDirCut.w, min(1.0f, spotDirCut.w + softSpan), cosTheta);
            }
        }

        if (projShadowSlicePlus1 > 0u &&
            ((uPunctualAndWaveBCounts.w & 65536u) != 0u) &&
            projClip.w > 1e-5f)
        {
            const float invProjW = rcp(projClip.w);
            const float2 shProjUv = projClip.xy * invProjW;
            const float shProjZ = projClip.z * invProjW;
            const float2 shUv = float2(shProjUv.x, 1.0f - shProjUv.y);
            if (shUv.x > 0.002f && shUv.x < 0.998f &&
                shUv.y > 0.002f && shUv.y < 0.998f &&
                shProjZ > 0.0f && shProjZ < 1.0f)
            {
                Texture2DArray<float> projShadowTex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8232u];
                const int projSlice = int(projShadowSlicePlus1 - 1u);
                const float projDim = (uWaterCausticsAndShadowDetailParams.w > 1e-6f)
                    ? clamp(floor(rcp(uWaterCausticsAndShadowDetailParams.w) + 0.5f), 128.0f, 4096.0f)
                    : 1024.0f;
                const float2 texelCoord = shUv * projDim - 0.5f;
                const int2 baseTexel = int2(floor(texelCoord));
                const int maxTexel = max(int(projDim) - 1, 0);
                const float rawSlope = saturate(unnormNdotL * invDist);
                const float refZ = shProjZ - max(0.0022f * (1.0f - rawSlope), 0.00085f);
                const int2 c0 = clamp(baseTexel + int2(-1, -1), int2(0, 0), int2(maxTexel, maxTexel));
                const int2 c1 = clamp(baseTexel,                int2(0, 0), int2(maxTexel, maxTexel));
                const int2 c2 = clamp(baseTexel + int2( 1,  1), int2(0, 0), int2(maxTexel, maxTexel));
                const float s11 = (refZ <= projShadowTex.Load(int4(c1.x, c1.y, projSlice, 0))) ? 1.0f : 0.0f;
                const float s00 = (refZ <= projShadowTex.Load(int4(c0.x, c0.y, projSlice, 0))) ? 1.0f : 0.0f;
                const float s20 = (refZ <= projShadowTex.Load(int4(c2.x, c0.y, projSlice, 0))) ? 1.0f : 0.0f;
                const float s02 = (refZ <= projShadowTex.Load(int4(c0.x, c2.y, projSlice, 0))) ? 1.0f : 0.0f;
                const float s22 = (refZ <= projShadowTex.Load(int4(c2.x, c2.y, projSlice, 0))) ? 1.0f : 0.0f;
                const float sum5 = s11 + s00 + s20 + s02 + s22;
                float projShadowVis = 1.0f;
                if (sum5 <= 0.001f)
                {
                    projShadowVis = 0.0f;
                }
                else if (sum5 < 4.999f)
                {
                    const float s10 = (refZ <= projShadowTex.Load(int4(c1.x, c0.y, projSlice, 0))) ? 1.0f : 0.0f;
                    const float s01 = (refZ <= projShadowTex.Load(int4(c0.x, c1.y, projSlice, 0))) ? 1.0f : 0.0f;
                    const float s21 = (refZ <= projShadowTex.Load(int4(c2.x, c1.y, projSlice, 0))) ? 1.0f : 0.0f;
                    const float s12 = (refZ <= projShadowTex.Load(int4(c1.x, c2.y, projSlice, 0))) ? 1.0f : 0.0f;
                    const float2 fTex = saturate(texelCoord - float2(baseTexel));
                    const float row0 = s00 * (1.0f - fTex.x) + s10 + s20 * fTex.x;
                    const float row1 = s01 * (1.0f - fTex.x) + s11 + s21 * fTex.x;
                    const float row2 = s02 * (1.0f - fTex.x) + s12 + s22 * fTex.x;
                    projShadowVis = (row0 * (1.0f - fTex.y) + row1 + row2 * fTex.y) * 0.25f;
                }
                coneAtten *= projShadowVis;
            }
        }

        if (projShadowSlicePlus1 == 0u || (uPunctualAndWaveBCounts.w & 65536u) == 0u)
        {
            if (!lampShareEvaluated)
            {
                lampShare = firedodoReadAirLightLampShare(airLampUvPlaceTrust, N);
                lampShareEvaluated = true;
            }
            cookieRgb *= lampShare;
        }
        const float3 baseRad = max(colorFalloff.xyz, 0.0f) * (distAtten * coneAtten) * cookieRgb;
        if (dot(baseRad, float3(1.0f, 1.0f, 1.0f)) <= 1e-6f)
        {
            continue;
        }

        const float rawNdotL = unnormNdotL * invDist;
        const float effNdotL = isTwoSidedCard
            ? lerp(saturate(rawNdotL), lerp(0.30f, 1.0f, abs(rawNdotL)), twoSidedWeight)
            : saturate(rawNdotL);
        if (!scatteringOnly)
        {
            if (useGltfPbrBrdf)
            {
                if (effNdotL > 1e-4f)
                {
                    float nlP = 0.001f;
                    float3 diffP = float3(0.0f, 0.0f, 0.0f);
                    float3 specP = float3(0.0f, 0.0f, 0.0f);
                    const float3 evalN = (isTwoSidedCard && rawNdotL < 0.0f) ? -N : N;
                    firedodoPbrPunctual(dc, sc, roughness, evalN, V, L_p, nlP, diffP, specP);
                    totalLit += clamp((isTwoSidedCard ? effNdotL : nlP) * (diffP + specP), 0.0f, 12.0f) * baseRad * 3.25f;
                    if (skinGloss > 1e-3f)
                    {
                        const float3 puncSkinGloss = baseRad * (firedodoSkinGlossTerm(skinGlossN, V, L_p, skinGlossVar) * skinGloss);
                        totalLit += puncSkinGloss;
                        outSkinDirectSpec += puncSkinGloss;
                    }
                    if (hairAnisoStrength > 1e-3f)
                    {
                        totalLit += firedodoEvalHairAnisotropicSpec(
                            evalN, hairTangent, V, L_p, linearAlbedo, roughness, hairStrandShift, hairAnisoStrength, baseRad * 0.85f, 1.0f);
                    }
                }
                if (projAmbiance > 1e-4f)
                {
                    float projAmbDa = (projAmbiance + (rawNdotL * rawNdotL * 0.5f + 0.5f) * projAmbiance) * distAtten * coneAtten;
                    projAmbDa = min(projAmbDa, saturate(1.0f - effNdotL * distAtten * coneAtten));
                    totalLit += dc * max(colorFalloff.xyz, 0.0f) * cookieRgb * projAmbDa;
                }
            }
            else
            {
                if (effNdotL > 1e-4f)
                {
                    float3 diffTerm = linearAlbedo * effNdotL;
                    float3 specTerm = float3(0.0f, 0.0f, 0.0f);
                    if (bpGloss > 1e-4f)
                    {
                        const float3 evalN = (isTwoSidedCard && rawNdotL < 0.0f) ? -N : N;
                        specTerm = firedodoEvalLegacyBlinnSpec(
                            evalN, V, L_p, bpGloss, 1.0f, float3(1.0f, 1.0f, 1.0f), linearSpecTint);
                        if (eyeGloss > 1e-3f)
                        {
                            specTerm *= (1.0f - saturate(eyeGloss) * 0.80f);
                        }
                    }
                    if (skinGloss > 1e-3f)
                    {
                        const float3 puncSkinGloss = firedodoSkinGlossTerm(skinGlossN, V, L_p, skinGlossVar) * skinGloss;
                        specTerm += puncSkinGloss;
                        outSkinDirectSpec += puncSkinGloss * baseRad;
                    }
                    if (hairAnisoStrength > 1e-3f)
                    {
                        const float3 evalHairN = (isTwoSidedCard && rawNdotL < 0.0f) ? -N : N;
                        const float bpHairRough = clamp(0.40f - bpGloss * 0.16f, 0.24f, 0.40f);
                        specTerm += firedodoEvalHairAnisotropicSpec(
                            evalHairN, hairTangent, V, L_p, linearAlbedo, bpHairRough, hairStrandShift, hairAnisoStrength, float3(0.85f, 0.85f, 0.85f), 1.0f);
                    }
                    totalLit += (diffTerm + specTerm) * baseRad;
                }
                if (projAmbiance > 1e-4f)
                {
                    float projAmbDa = (projAmbiance + (rawNdotL * rawNdotL * 0.5f + 0.5f) * projAmbiance) * distAtten * coneAtten;
                    projAmbDa = min(projAmbDa, saturate(1.0f - effNdotL * distAtten * coneAtten));
                    totalLit += linearAlbedo * max(colorFalloff.xyz, 0.0f) * cookieRgb * projAmbDa;
                }
            }
            if (eyeGloss > 1e-3f)
            {
                totalLit += baseRad * (firedodoEyeGlossTerm(skinGeomN, V, L_p, eyeGlossVar) * eyeGloss);
            }
        }
        // R81 (B12): Evaluate dermal & foliage SSS + Peach Fuzz sheen for local point/spot lights.
        if (sssPunctualActive)
        {
            totalLit += firedodoEvalSubsurfaceScattering(
                linearAlbedo, N, V, L_p, baseRad * 0.70f, 1.0f,
                metallic,
                // An old-style surface without a gloss map has roughness 1. That says nothing about how light
                // scatters below the surface, and it used to switch the scattering off for most skins.
                useGltfPbrBrdf ? roughness : 0.5f,
                sssAllowFoliage, sssAllowSkin, skinClass, skinCurvature) * (sssAllowFoliage ? twoSidedWeight : 1.0f);
            if (!scatteringOnly && sssAllowSkin && skinClass < 2u && rawNdotL < 0.08f &&
                skinCurvature > 0.55f && uSkinDetailParams.x > 1e-3f)
            {
                const float transW = firedodoSkinScatterWeight(
                    skinClass, linearAlbedo, useGltfPbrBrdf ? roughness : 0.5f, saturate(1.0f - metallic * 4.0f));
                if (transW > 0.01f)
                {
                    const float estThickM = lerp(0.040f, 0.009f, smoothstep(0.55f, 0.95f, skinCurvature));
                    totalLit += firedodoSkinTransmissionTerm(skinGeomN, V, L_p, estThickM) *
                        linearAlbedo * baseRad * (0.50f * transW * uSkinDetailParams.x);
                }
            }
            if (!scatteringOnly && skinSheenWeight > 1e-3f)
            {
                const float3 puncSkinFuzz = firedodoSkinSheenTerm(skinGeomN, V, L_p, linearAlbedo) * (baseRad * (0.55f * skinSheenWeight));
                totalLit += puncSkinFuzz;
                outSkinDirectSpec += puncSkinFuzz;
            }
        }
#ifdef FIREDODO_FUR_SHELL_PASS
        if (!scatteringOnly && furSheenStrength > 1e-3f)
        {
            totalLit += firedodoEvalFurCharlieSheen(
                skinGeomN, V, L_p, furSheenAlbedo, furHeightH, furSheenRough, furSheenStrength) * (baseRad * 0.72f);
            const float furWrapP = max(0.0f, (rawNdotL + 0.30f) / 1.30f) - saturate(rawNdotL);
            if (furWrapP > 1e-4f)
            {
                totalLit += linearAlbedo * baseRad * (furWrapP * 0.24f * saturate(furSheenStrength));
            }
        }
#endif
    }
    return totalLit;
}

float3 firedodoEvaluateBindlessPunctualLights(
    float3 posCamRel,
    float3 N,
    float3 V,
    float3 linearAlbedo,
    float3 linearSpecTint,
    float roughness,
    float metallic,
    bool useGltfPbrBrdf,
    bool isTwoSidedCard)
{
    float3 unusedSkinDirectSpec = float3(0.0f, 0.0f, 0.0f);
    return firedodoEvaluateBindlessPunctualLightsEx(
        posCamRel, N, V, linearAlbedo, linearSpecTint, roughness, metallic, useGltfPbrBrdf, isTwoSidedCard,
        false, false, false, 0u, 0.0f, float3(0.0f, 0.0f, 1.0f), 0.0f,
        float3(1.0f, 1.0f, 1.0f), 1.0f, 0.0f, float3(0.0f, 0.0f, -1.0f), 0.0f,
        0.0f, 0.42f, float3(0.0f, 0.0f, 1.0f), float4(0.0f, 0.0f, 0.0f, 0.0f), float4(0.0f, 0.0f, 0.0f, 0.0f),
        0.0f, 0.0f, unusedSkinDirectSpec
#ifdef FIREDODO_FUR_SHELL_PASS
        , 0.0f, 0.5f, 0.55f, float3(0.0f, 0.0f, 0.0f)
#endif
    );
}
)") + std::string(R"(
bool firedodoEvaluateBindlessTerrainSplat4(
    float3 worldCamRel,
    float2 dWorldXYDx,
    float2 dWorldXYDy,
    float4 vertWeightsRaw,
    float3 geomN,
    float camDist,
    inout float3 outLinearAlbedo,
    inout float3 outSrgbAlbedo,
    inout float3 outN,
    inout float outRoughness,
    inout float outMetallic,
    inout float outAoFactor,
    out bool outRegionIsPbr)
{
    outRegionIsPbr = false;
    const uint terrRegionCount = min(uPunctualAndWaveBCounts.y, 32u);
    if (terrRegionCount == 0u)
    {
        return false;
    }
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    const uint regionIdx = (pkt.metaPacked.x >> 3u) & 31u;
    if (regionIdx >= terrRegionCount)
    {
        return false;
    }
    StructuredBuffer<FiredodoGpuTerrainRegionMaterial> gTerrRegions = ResourceDescriptorHeap[uSrvHeapFrameBase + 8213u];
    const FiredodoGpuTerrainRegionMaterial reg = gTerrRegions[regionIdx];
    if (reg.regionParams.z <= 0.5f)
    {
        return false;
    }

    const float4 posW = max(vertWeightsRaw, 0.0f);
    const float wTotal = dot(posW, float4(1.0f, 1.0f, 1.0f, 1.0f));
    const float4 weights = (wTotal > 1e-4f) ? (posW / wTotal) : float4(1.0f, 0.0f, 0.0f, 0.0f);
    const float2 regionLocalXY = (worldCamRel.xy + uCameraOriginAndTime.xy) - reg.regionParams.xy;
    SamplerState terrWrapSamp = SamplerDescriptorHeap[NonUniformResourceIndex(firedodoSamplerBankBase() + (pkt.metaPacked.x & 7u))];

    const float normDistFade = 1.0f - saturate((camDist - 16.0f) * 0.018f) * 0.65f;
    const float detileBlend = (camDist > 16.0f) ? (saturate((camDist - 16.0f) * 0.020f) * 0.34f) : 0.0f;

    float3 linSum = float3(0.0f, 0.0f, 0.0f);
    float3 srgbSum = float3(0.0f, 0.0f, 0.0f);
    float2 normXYSum = float2(0.0f, 0.0f);
    float roughSum = 0.0f;
    float metalSum = 0.0f;
    float aoSum = 0.0f;
    float activeWSum = 0.0f;

    [unroll]
    for (uint li = 0u; li < 4u; ++li)
    {
        const float w = weights[li];
        if (w > 0.004f)
        {
            const uint albSlot = min(reg.albedoSrvSlots[li], 32767u);
            const uint normSlot = min(reg.normalSrvSlots[li], 32767u);
            const uint ormSlot = min(reg.ormSrvSlots[li], 32767u);
            const uint lFlags = reg.layerFlags[li];
            const float4 uvSO = reg.uvScaleOffset[li];
            const float3 bcf = max(reg.baseColorFactor[li].rgb, 0.0f);
            const bool layerPbr = ((lFlags & 1u) != 0u);

            const float2 lUv = regionLocalXY * uvSO.xy + uvSO.zw;
            const float2 dLUvDx = dWorldXYDx * uvSO.xy;
            const float2 dLUvDy = dWorldXYDy * uvSO.xy;

            Texture2D<float4> albTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + ((albSlot != 0u) ? albSlot : 1u))];
            float3 albRgb = albTex.SampleGrad(terrWrapSamp, lUv, dLUvDx, dLUvDy).rgb;
            if (!layerPbr && detileBlend > 1e-4f)
            {
                const float3 macroRgb = albTex.SampleGrad(
                    terrWrapSamp,
                    lUv * 0.37f + float2(0.17f, 0.43f),
                    dLUvDx * 0.37f,
                    dLUvDy * 0.37f).rgb;
                albRgb = lerp(albRgb, macroRgb, detileBlend);
            }

            const float3 layerLin = firedodoSrgbToLinearRgb(albRgb) * (layerPbr ? bcf : firedodoSrgbToLinearRgb(saturate(bcf)));
            const float3 layerSrgb = saturate(albRgb * bcf);
            linSum += layerLin * w;
            srgbSum += layerSrgb * w;

            float layerRough = clamp(reg.roughnessFactors[li], 0.04f, 1.0f);
            float layerMetal = layerPbr ? saturate(reg.metallicFactors[li]) : 0.0f;
            float layerAo = 1.0f;
            if ((lFlags & 4u) != 0u && ormSlot > 0u)
            {
                Texture2D<float4> ormTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + ormSlot)];
                const float4 ormSample = ormTex.SampleGrad(terrWrapSamp, lUv, dLUvDx, dLUvDy);
                layerAo = layerPbr ? saturate(ormSample.r) : lerp(1.0f, saturate(ormSample.r), 0.65f);
                layerRough = clamp(layerRough * ormSample.g, 0.04f, 1.0f);
                layerMetal = layerPbr ? saturate(layerMetal * ormSample.b) : 0.0f;
            }
            roughSum += layerRough * w;
            metalSum += layerMetal * w;
            aoSum += layerAo * w;

            if ((lFlags & 2u) != 0u && normSlot > 0u)
            {
                Texture2D<float4> normTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + normSlot)];
                const float2 nXY = (normTex.SampleGrad(terrWrapSamp, lUv, dLUvDx, dLUvDy).xy * 2.0f - 1.0f) * (reg.normalScales[li] * normDistFade);
                normXYSum += nXY * w;
            }
            activeWSum += w;
        }
    }

    const float invActiveW = 1.0f / max(activeWSum, 1e-4f);
    outRegionIsPbr = (reg.regionParams.w > 0.5f);
    outLinearAlbedo = max(linSum * invActiveW, 0.0f);
    outSrgbAlbedo = saturate(srgbSum * invActiveW);
    outRoughness = clamp(roughSum * invActiveW, 0.04f, 1.0f);
    outMetallic = saturate(metalSum * invActiveW);
    outAoFactor = saturate(aoSum * invActiveW);

    const float2 avgNormXY = normXYSum * invActiveW;
    if (dot(avgNormXY, avgNormXY) > 1e-6f)
    {
        const float normZ = sqrt(saturate(1.0f - dot(avgNormXY, avgNormXY)));
        float3 T_terr = float3(1.0f, 0.0f, 0.0f) - geomN * geomN.x;
        const float tLenSq = dot(T_terr, T_terr);
        T_terr = (tLenSq > 1e-6f) ? (T_terr * rsqrt(tLenSq)) : float3(0.0f, 1.0f, 0.0f);
        const float3 B_terr = normalize(cross(geomN, T_terr));
        const float3 pertN = geomN * max(normZ, 0.25f) + T_terr * avgNormXY.x + B_terr * avgNormXY.y;
        const float pLenSq = dot(pertN, pertN);
        if (pLenSq > 1e-6f && isfinite(pLenSq))
        {
            outN = pertN * rsqrt(pLenSq);
        }
    }
    return true;
}
#endif
)") + std::string(R"(
float firedodoApplySpecularAA(float roughness, float3 dNdx, float3 dNdy, float extraNormVar = 0.0f)
{
    if ((uPunctualAndWaveBCounts.w & 262144u) == 0u)
    {
        return roughness;
    }
    const float normVar = dot(dNdx, dNdx) + dot(dNdy, dNdy) + max(0.0f, extraNormVar);
    if (normVar <= 1e-8f)
    {
        return roughness;
    }
    const float sigma2 = clamp(uClusteredAndSpecularAaParams.z, 0.01f, 1.0f) * 0.25f;
    const float kappa = min(clamp(uClusteredAndSpecularAaParams.w, 0.01f, 0.5f), 0.045f);
    const float kernelRoughness2 = min(2.0f * sigma2 * normVar, kappa);
    const float a = roughness * roughness;
    const float filteredA2 = saturate(a * a + kernelRoughness2);
    return clamp(max(roughness, sqrt(sqrt(filteredA2))), 0.04f, 1.0f);
}

// Wildfire R158: Orient smooth interpolated normals without flipping curved front-facing PBR
// silhouettes 180 deg into solid geometry (eliminates black outline rim on curved PBR meshes).
float3 firedodoOrientLitNormal(
    float3 unitN,
    float3 V,
    float3 dPosDx,
    float3 dPosDy,
    bool isFrontFace,
    float worldDet,
    float minNdotV)
{
    const bool effectiveFrontFace = (worldDet < 0.0f) ? !isFrontFace : isFrontFace;
    float nv = dot(unitN, V);
    if (!effectiveFrontFace)
    {
        if (nv < 0.0f)
        {
            unitN = -unitN;
            nv = -nv;
        }
    }
    else if (nv < 0.0f)
    {
        float3 triN = cross(dPosDx, dPosDy);
        const float triLenSq = dot(triN, triN);
        bool opposesTriFace = false;
        if (triLenSq > 1e-12f && isfinite(triLenSq))
        {
            triN *= rsqrt(triLenSq);
            if (dot(triN, V) < 0.0f)
            {
                triN = -triN;
            }
            opposesTriFace = (dot(unitN, triN) < -0.15f);
        }
        if (nv < -0.55f || opposesTriFace)
        {
            unitN = -unitN;
            nv = -nv;
        }
    }
    if (nv < minNdotV)
    {
        const float3 projN = unitN - V * (nv - minNdotV);
        const float projLenSq = dot(projN, projN);
        unitN = (projLenSq > 1e-8f && isfinite(projLenSq)) ? (projN * rsqrt(projLenSq)) : V;
    }
    return unitN;
}
)") + std::string(R"(
#ifdef FIREDODO_SM66_BINDLESS
// Physically coherent PT-matched indirect occlusion for alpha-blend & rigged hair cards under DXR Path Tracing.
// - Rigged hair/clothing tracks outdoor Midday PT GI (0.68..0.94, matching dxrTracePixelBody outdoorFloorScale 0.64..0.78)
//   with only gentle 10% shadow-canopy softening (eliminating pitch-black hair and hard CSM shadow cliffs on back-facing hair),
//   and smoothly tracks Sunset/Night dark PT GI (0.28..0.44 with probe, 0.20..0.34 without probe/classic) so white alpha
//   never jumps back to 1.0x flat raster ambient and blows out chalk-white over the dark Sunset avatar.
// - Non-rigged matte world alpha overlays preserve seamless daylight shadow matching while also tracking low-sun Sunset PT GI.
float firedodoComputeAlphaPtIndirectOcc(
    float3 linSunRgb,
    float3 L,
    float3 N,
    float shadowVis,
    float effSsShadowW,
    float outAlpha,
    bool isRiggedCard,
    bool isMatteWorldOverlay,
    bool isNonRiggedWorldAlpha,
    bool hasPtIrrProbe,
    float hdrGlowMask)
{
    const float linSunPeak = max(linSunRgb.r, max(linSunRgb.g, linSunRgb.b));
    const float linSunLuma = dot(linSunRgb, float3(0.2126f, 0.7152f, 0.0722f));
    const float sunPresence = smoothstep(0.05f, 0.25f, linSunPeak);
    const float dayBounce = smoothstep(0.02f, 0.20f, linSunLuma * saturate(L.z));
    const float hemiUp = saturate(N.z * 0.5f + 0.5f);

    if (isRiggedCard)
    {
        const float glowSpare = saturate(hdrGlowMask * 4.0f);
        const float lowSunSkyBase = hasPtIrrProbe ? lerp(0.28f, 0.44f, hemiUp) : lerp(0.20f, 0.34f, hemiUp);
        const float middaySkyBase = lerp(0.76f, 0.94f, hemiUp);
        const float baseGi = lerp(lowSunSkyBase, middaySkyBase, dayBounce);
        const float shadowSoften = lerp(0.90f, 1.0f, shadowVis);
        return lerp(saturate(baseGi * shadowSoften), 1.0f, glowSpare);
    }

    if (isNonRiggedWorldAlpha)
    {
        const float targetShadowMin = lerp(0.22f, 0.30f, sunPresence);
        const float alphaMatteW = isMatteWorldOverlay ? smoothstep(0.03f, 0.18f, outAlpha) : 0.0f;
        const float shadowOccW = max(effSsShadowW, alphaMatteW * sunPresence);
        float occ = (shadowOccW > 1e-4f)
            ? lerp(1.0f, targetShadowMin, shadowOccW * (1.0f - shadowVis))
            : 1.0f;
        if (alphaMatteW > 1e-4f && dayBounce < 0.999f)
        {
            const float lowSunMatteTarget = hasPtIrrProbe ? lerp(0.32f, 0.48f, hemiUp) : lerp(0.22f, 0.36f, hemiUp);
            const float lowSunOcc = lerp(1.0f, lowSunMatteTarget, alphaMatteW * (1.0f - dayBounce));
            occ = min(occ, lowSunOcc);
        }
        return occ;
    }

    return 1.0f;
}
#endif
)") + std::string(R"(
#ifdef FIREDODO_SM66_BINDLESS
// Traced light in the air in front of the camera, which CSDxrAirLightMain filled in during the last frame. The
// grid is described in firedodo_d3d12_dxr_air_light_internal.h, and these numbers are the same as there.
static const float kAirNear = 0.25f;
static const float kAirFar = 96.0f;
static const float kAirCellsZ = 48.0f;
static const float kAirPages = 10.0f;

struct FiredodoAirLight
{
    float3 bounced;   // light that falls on the surface after it has bounced
    float missing;    // brightness that an avatar gets on top of that
    float around;     // how light the surroundings are, as a share of the ambient light
    float3 lampShare; // how much of the light of the lamps gets here
    float trust;      // 0 where the grid knows nothing
    float4 lampUvPlaceTrust; // (uv.x, uv.y, place, trust) for lazy 6-page lampShare sampling
};

// room-light-copy-begin: the same text stands in the ray tracing shader, the final mix and the lit shader.
// The light of a dark place, raised to a level the eye can work with, the way eyes get used to a dark room.
// ambient: what the raster gives the surface. around: how light the surroundings are that it looks at, as a share
// of that. most: the share that dark surroundings are raised to, 0 for none. Everything in a place comes up
// together, so what was lighter stays lighter, and nothing gets lighter than the raster has it. Light shade
// outdoors gets little of this, and places that are light already nothing.
// counted: how much of the ambient light counts, see below.
float3 firedodoRoomLight(float3 light, float3 ambient, float around, float most, float counted)
{
    const float from = clamp(around / counted, 0.0009765625f, 0.999f);
    const float to = most * pow(saturate(from / max(most, 1e-3f)), 0.03f);
    if (from >= to)
    {
        return light;
    }
    const float lift = (to * (1.0f - from)) / (from * (1.0f - to));
    // A closed room without any lamp has nothing to raise. It gets the least the scale knows.
    const float3 usual = ambient * counted;
    const float3 share = saturate(light / max(usual, 1e-6f) + 0.0009765625f);
    const float3 raised = usual * (lift * share / (1.0f + (lift - 1.0f) * share));
    return lerp(light, max(light, raised), saturate(1.5f * (1.0f - from)));
}

// The regions of Second Life give a room anything from a hundredth of the light that the eye needs to ten times as
// much. All of it counts up to "enough", the light that looks good on the screen. A region with more is treated as
// if it had about that much. rasterLuma: how light the raster has a surface, without the colour of the surface.
float firedodoRoomLightCounted(float rasterLuma, float enough)
{
    const float over = rasterLuma / max(enough, 1e-4f);
    const float over2 = over * over;
    return rsqrt(sqrt(1.0f + over2 * over2));
}

// The bounced light carries its surroundings in alpha, in halvings of the ambient light. Every valid ray is above 0.
float firedodoAlphaOfDarkSteps(float steps)
{
    return 0.85f - 0.04f * steps;
}

float firedodoAroundOfAlpha(float a)
{
    return exp2((a - 0.85f) * 25.0f);
}
// room-light-copy-end

// air-facing-copy-begin: the same text stands in the ray tracing shader and the lit shader.
// Light that falls on a surface facing n, from its mean over all directions and the way it leans. Light that is
// the same all around gives itself. Light from one side gives its full strength where the surface faces it.
float firedodoAirLightFacing(float4 light, float3 n)
{
    const float mean = max(light.x, 0.0f);
    if (mean <= 1e-6f)
    {
        return 0.0f;
    }
    const float lenSq = dot(light.yzw, light.yzw);
    if (lenSq <= 1e-12f)
    {
        return mean;
    }
    const float invLen = rsqrt(lenSq);
    const float len = lenSq * invLen;
    const float r = min(len / mean, 0.999f);
    const float q = saturate(0.5f + 0.5f * dot(light.yzw, n) * invLen);
    const float p = 1.0f + 2.0f * r;
    const float even = (1.0f - r) / (1.0f + r);
    return mean * (even + (1.0f - even) * (p + 1.0f) * pow(q, p));
}
// air-facing-copy-end

FiredodoAirLight firedodoReadAirLight(float3 posCamRel, float3 n)
{
    FiredodoAirLight air;
    air.bounced = float3(0.0f, 0.0f, 0.0f);
    air.missing = 0.0f;
    air.around = 1.0f;
    air.lampShare = float3(1.0f, 1.0f, 1.0f);
    air.trust = 0.0f;
    air.lampUvPlaceTrust = float4(0.0f, 0.0f, 0.0f, 0.0f);
#ifdef FIREDODO_OPAQUE_MASK_PASS_ONLY
    return air;
#else
    // Only surfaces that one can see through, and not the picture in a flat mirror, which has a camera of its own.
    const float4 pos = float4(posCamRel, 1.0f);
    const float depth = dot(uAirLightRow[2], pos);
    if (uAirLightParams.x <= 0.0f || (uPassModeAndFlags & 0xFFu) < 4u || (uPassModeAndFlags & 262144u) != 0u || depth <= 0.05f)
    {
        return air;
    }
    const float2 uv = 0.5f + 0.5f * float2(dot(uAirLightRow[0], pos), -dot(uAirLightRow[1], pos)) / depth;
    // Half a cell closer to the camera, because the light behind the surface does not count.
    const float halfCell = 0.5f / kAirCellsZ;
    const float place = clamp(log2(max(depth, kAirNear) / kAirNear) / log2(kAirFar / kAirNear) - halfCell, halfCell, 1.0f - halfCell);
    Texture3D<float4> grid = ResourceDescriptorHeap[uSrvHeapFrameBase + uint(uAirLightParams.y + 0.5f)];
    SamplerState sClampUnbiased = SamplerDescriptorHeap[firedodoSamplerBankBase() + 8u];
    const float3 known = grid.SampleLevel(sClampUnbiased, float3(uv, (9.0f + place) / kAirPages), 0.0f).xyz;
    air.trust = smoothstep(0.01f, 0.06f, known.x) * (1.0f - smoothstep(0.8f * kAirFar, kAirFar, depth));
    if (air.trust <= 0.0f)
    {
        return air;
    }
    air.missing = known.y / known.x;
    air.around = exp2(-known.z / known.x);
    [unroll]
    for (uint c = 0u; c < 3u; ++c)
    {
        air.bounced[c] = firedodoAirLightFacing(
            grid.SampleLevel(sClampUnbiased, float3(uv, (float(c) + place) / kAirPages), 0.0f), n) / known.x;
    }
    // Defer the 6-page lamp occlusion lookup (pages 3..8) to firedodoEvaluateBindlessPunctualLights
    // so alpha pixels with 0 illuminating punctual lights skip 6 3D trilinear fetches + 6 pow() ops.
    if (uPunctualAndWaveBCounts.x > 0u)
    {
        air.lampUvPlaceTrust = float4(uv.x, uv.y, place, air.trust);
    }
    return air;
#endif
}

float3 firedodoReadAirLightLampShare(float4 uvPlaceTrust, float3 n)
{
    if (uvPlaceTrust.w <= 0.0f)
    {
        return float3(1.0f, 1.0f, 1.0f);
    }
    Texture3D<float4> grid = ResourceDescriptorHeap[uSrvHeapFrameBase + uint(uAirLightParams.y + 0.5f)];
    SamplerState sClampUnbiased = SamplerDescriptorHeap[firedodoSamplerBankBase() + 8u];
    float3 ls = float3(1.0f, 1.0f, 1.0f);
    [unroll]
    for (uint lc = 0u; lc < 3u; ++lc)
    {
        const float through = firedodoAirLightFacing(
            grid.SampleLevel(sClampUnbiased, float3(uvPlaceTrust.xy, (3.0f + float(lc) + uvPlaceTrust.z) / kAirPages), 0.0f), n);
        const float unblocked = firedodoAirLightFacing(
            grid.SampleLevel(sClampUnbiased, float3(uvPlaceTrust.xy, (6.0f + float(lc) + uvPlaceTrust.z) / kAirPages), 0.0f), n);
        ls[lc] = (unblocked > 1e-6f) ? saturate(through / unblocked) : 1.0f;
    }
    return lerp(float3(1.0f, 1.0f, 1.0f), ls, uvPlaceTrust.w);
}

// The light that a see-through surface gets in the place of the raster ambient light. It follows the rule of
// PSDxrHdrComposite, so that cloth and make-up match the skin they lie on.
float3 firedodoAirLightInPlaceOf(FiredodoAirLight air, float3 rasterLight, bool isRigged)
{
    const float leastShare = uAirLightParams.z;
    const float3 lw = float3(0.2126f, 0.7152f, 0.0722f);
    const float rasterLuma = dot(rasterLight, lw);
    const float missing = isRigged ? (air.missing / max(rasterLuma, 1e-7f)) : 0.0f;
    const float3 light = firedodoRoomLight(
        air.bounced + rasterLight * missing, rasterLight, air.around, uAirLightParams.w,
        firedodoRoomLightCounted(rasterLuma, uAirLightParams.x));
    if (!isRigged)
    {
        return max(light, rasterLight * leastShare);
    }
    const float day = saturate((leastShare - 0.165f) * (1.0f / 0.085f));
    const float3 least = rasterLight * lerp(leastShare, max(leastShare, 0.38f), day);
    const float leastLuma = dot(least, lw);
    const float luma = dot(light, lw);
    return (luma < leastLuma)
        ? lerp(least, light, saturate(luma / max(leastLuma, 1e-7f)) * 0.35f)
        : max(light, least * 0.88f);
}

// The reflections of the raster probes know nothing of the walls around. They darken with the light, and never
// get brighter than the probes are.
float firedodoAirReflectionShare(float3 light, float3 rasterLight)
{
    const float3 lw = float3(0.2126f, 0.7152f, 0.0722f);
    return clamp(dot(light, lw) / max(dot(rasterLight, lw), 1e-7f), uAirLightParams.z, 1.0f);
}
#endif
)") + std::string(R"(
// split-light-copy-begin: the same text stands in both lit shaders and the final mix.
// The final mix gets the ambient light together with the colour of the surface. How light it is without that colour
// lies in alpha, on top of the 1 of the world or the 2 of avatars.
float firedodoAlphaOfLuma(float luma)
{
    return 0.45f * max(luma, 0.0f) / (max(luma, 0.0f) + 0.5f);
}

float firedodoLumaOfAlpha(float a)
{
    const float share = min(frac(a) * (1.0f / 0.45f), 0.98f);
    return 0.5f * share / (1.0f - share);
}
// split-light-copy-end

float firedodoPerceptualGlowMask(float linearGlow)
{
    // Wildfire R159f: Gentle perceptual lift so low-range 0.05..0.25 fairy lights and lamp bulbs
    // stay crisp and visible without blowing out dense bulb clusters into whiteout.
    const float g = saturate(linearGlow);
    return (g > 1e-4f) ? pow(g, 0.85f) : 0.0f;
}

float4 shadeLitMeshCommonWithGlow(
    VS3DOut input,
    float2 baseUv,
    float3 baseRgb,
    float texAlpha,
    float outAlpha,
    uint matFlags,
    float3 rawFilteredBaseRgb,
    bool isParticle,
    bool writeHdrGlowToAlpha,
    bool isFrontFace,
    bool emitDualSrcGlow,
    out float outHdrGlowMask)
{
    outHdrGlowMask = 0.0f;
    float3 splitDiffAmb = float3(0.0f, 0.0f, 0.0f);
    float3 splitSpecIbl = float3(0.0f, 0.0f, 0.0f);
    const bool hasGlowMaskOutput = writeHdrGlowToAlpha || emitDualSrcGlow;
    const float3 dSurfPosDx = ddx(input.worldCamRel);
    const float3 dSurfPosDy = ddy(input.worldCamRel);
#if defined(FIREDODO_ALPHA_PASS_ONLY) && defined(FIREDODO_ALPHA_MAT_KIND) && (FIREDODO_ALPHA_MAT_KIND == 2)
    const bool isGltfPbr = false;
#elif defined(FIREDODO_ALPHA_PASS_ONLY) && defined(FIREDODO_ALPHA_MAT_KIND) && (FIREDODO_ALPHA_MAT_KIND == 3)
    const bool isGltfPbr = true;
#else
    bool isGltfPbr = ((matFlags & 32u) != 0u);
#endif
#if defined(FIREDODO_ALPHA_PASS_ONLY) || defined(FIREDODO_OPAQUE_MASK_PASS_ONLY)
    const bool isTerrainMat = false;
#else
    const bool isTerrainMat = ((matFlags & 2048u) != 0u);
#endif
#ifdef FIREDODO_SM66_BINDLESS
    const bool hasPunctualLights = (uPunctualAndWaveBCounts.x > 0u);
#else
    const bool hasPunctualLights = false;
#endif
#ifdef FIREDODO_HDR_WORLD_RTV
    const bool hasLiveA4Sky = (uPbrSelectedLightAndClassicMode.w >= 0.0f) &&
        (uPbrScalesAndDensity.w > 0.5f) &&
        ((uPbrScalesAndDensity.x + uPbrScalesAndDensity.y) > 0.01f);
    bool useLinearMeshAlbedo = isGltfPbr || hasLiveA4Sky || hasPunctualLights;
#else
    const bool hasLiveA4Sky = false;
    bool useLinearMeshAlbedo = isGltfPbr;
#endif
    float3 classifierAlbedo = saturate(baseRgb);
    float3 albedo = classifierAlbedo;
    if (isGltfPbr)
    {
        // Decode the hardware-filtered UNORM baseColor sample via exact srgb_to_linear BEFORE
        // multiplying by linear vertex color and linear baseColorFactor (preserving HDR > 1 factors).
        albedo = max(firedodoSrgbToLinearRgb(rawFilteredBaseRgb) * input.color.rgb * max(uBaseColorFactor.rgb, 0.0f), 0.0f);
    }
    else if (useLinearMeshAlbedo)
    {
        // Stock softenLightF.glsl:892 decodes Blinn-Phong diffuse*vertexColor from sRGB into linear HDR before lighting.
        float3 srgbDiffuse = max(rawFilteredBaseRgb * max(input.color.rgb, 0.0f) * max(uBaseColorFactor.rgb, 0.0f), 0.0f);
        albedo = firedodoSrgbToLinearRgb(srgbDiffuse);
    }

    if ((matFlags & (1u << 21u)) != 0u)
    {
        classifierAlbedo = saturate(uBaseColorFactor.rgb);
        albedo = useLinearMeshAlbedo ? firedodoSrgbToLinearRgb(classifierAlbedo) : classifierAlbedo;
        outAlpha = 1.0f;
    }

    // Uniform-control-flow derivatives for optional fullbright emissive map (0 divergent-gradient warnings)
#if defined(FIREDODO_PBR_ROLE_UV) || defined(FIREDODO_SM66_BINDLESS)
    const float2 fbEmissiveUv = ((matFlags & 262144u) != 0u) ? input.emissiveUv : baseUv;
#else
    const float2 fbEmissiveUv = baseUv;
#endif
    const float2 dFbEmUvDx = ddx(fbEmissiveUv);
    const float2 dFbEmUvDy = ddy(fbEmissiveUv);
    const float2 dFbBaseUvDx = ddx(baseUv);
    const float2 dFbBaseUvDy = ddy(baseUv);
#ifdef FIREDODO_OPAQUE_MASK_PASS_ONLY
    const float softParticleFade = 1.0f;
#else
    const float softParticleFade = firedodoComputeSoftParticleFade(
        input.positionCS.xy, input.worldCamRel, baseUv, isParticle);
#endif

    // kMatFlagUnlitFullbright (1u << 20 = 0x00100000u) or kMatFlagImpostorSolidJellyDoll (1u << 21 = 0x00200000u):
    // Zero dependence on input.normalWS, NdotL, specular, env reflection, or CSM shadow map.
    // Paket 3: Allow legacy Fullbright+Shiny (uMaterialParams.y > 0) through the legacy path so applyLegacyEnv still runs.
#ifdef FIREDODO_ALPHA_UNLIT_FAST
    if (true)
#else
    if ((matFlags & 0x00200000u) != 0u || ((matFlags & 0x00100000u) != 0u && (isGltfPbr || uMaterialParams.y <= 1e-4f)))
#endif
    {
        float3 lit = albedo;
        const float camDistSq = dot(input.worldCamRel, input.worldCamRel);
        const float invCamDist = rsqrt(max(camDistSq, 1e-8f));
        const float dist = camDistSq * invCamDist;
        const bool useCoherentA4Pbr = (isGltfPbr && (uPbrSelectedLightAndClassicMode.w >= 0.0f)) || hasLiveA4Sky;
        const bool a4ClassicMode = useCoherentA4Pbr && (uPbrSelectedLightAndClassicMode.w > 0.5f);

        // Preserve hdrGlowEmissive / DIFFUSE_ALPHA_MODE_EMISSIVE on Fullbright+Glow faces (never on SolidJellyDoll 0x00200000u)
        float fbHdrGlowMask = 0.0f;
        if ((matFlags & 0x00200000u) == 0u)
        {
            const float fbEmissiveBoost = max(uMaterialParams.z, 0.0f);
            float3 fbGlowAdd = float3(0.0f, 0.0f, 0.0f);
            if (isGltfPbr)
            {
#if defined(FIREDODO_PBR_EMISSIVE_RGB) || defined(FIREDODO_SM66_BINDLESS)
#ifdef FIREDODO_SM66_BINDLESS
                const bool fbPbrEmActive = isBindlessPbrEmissiveRgbActive();
#else
                const bool fbPbrEmActive = true;
#endif
                if (fbPbrEmActive && (matFlags & 32768u) != 0u)
                {
                    if (uPbrEmissiveRgb.w == 4.0f)
                    {
                        const float3 pbrTeEm = max(uPbrEmissiveRgb.rgb, 0.0f);
                        const float pbrTePeak = max(pbrTeEm.r, max(pbrTeEm.g, pbrTeEm.b));
                        const float pbrTeGain = hasGlowMaskOutput ? 0.45f : clamp(2.15f + min(pbrTePeak, 2.5f) * 0.75f, 2.15f, 4.0f);
                        fbGlowAdd = pbrTeEm * pbrTeGain;
                        fbHdrGlowMask = max(fbHdrGlowMask, firedodoPerceptualGlowMask(pbrTePeak * 0.85f));
                    }
                    else if (uPbrEmissiveRgb.w == 3.0f)
                    {
                        const float3 pbrTeEm = max(uPbrEmissiveRgb.rgb, 0.0f);
                        const float pbrTePeak = max(pbrTeEm.r, max(pbrTeEm.g, pbrTeEm.b));
                        const float pbrTeGain = hasGlowMaskOutput ? 0.45f : clamp(2.15f + min(pbrTePeak, 2.5f) * 0.75f, 2.15f, 4.0f);
                        fbGlowAdd = firedodoSrgbToLinearRgb(rawFilteredBaseRgb) * pbrTeEm * pbrTeGain;
                        fbHdrGlowMask = max(fbHdrGlowMask, firedodoPerceptualGlowMask(pbrTePeak * 0.85f));
                    }
                    else if (uPbrEmissiveRgb.w > 1.5f)
                    {
                        if ((matFlags & 4u) != 0u)
                        {
                            const float3 emS = firedodoSampleEmissiveWrap(fbEmissiveUv, dFbEmUvDx, dFbEmUvDy).rgb;
                            fbGlowAdd = firedodoSrgbToLinearRgb(emS) * max(uPbrEmissiveRgb.rgb, 0.0f);
                        }
                    }
                    else if (uPbrEmissiveRgb.w > 0.5f)
                    {
                        fbGlowAdd = max(uPbrEmissiveRgb.rgb, 0.0f);
                    }
                }
                else
#endif
                if (fbEmissiveBoost > 0.0f && (matFlags & 4u) != 0u)
                {
                    const float3 emS = firedodoSampleEmissiveWrap(fbEmissiveUv, dFbEmUvDx, dFbEmUvDy).rgb;
                    fbGlowAdd = firedodoSrgbToLinearRgb(emS) * fbEmissiveBoost;
                }
                if ((matFlags & 1024u) != 0u && fbEmissiveBoost > 0.0f)
                {
                    fbHdrGlowMask = max(fbHdrGlowMask, firedodoPerceptualGlowMask(fbEmissiveBoost * 0.85f));
                }
            }
)") + std::string(R"(
            else if (fbEmissiveBoost > 0.0f)
            {
                if ((matFlags & 4u) != 0u)
                {
                    const float3 emS = firedodoSampleEmissiveWrap(baseUv, dFbBaseUvDx, dFbBaseUvDy).rgb;
                    fbGlowAdd = (useLinearMeshAlbedo ? firedodoSrgbToLinearRgb(emS) : emS) * fbEmissiveBoost;
                }
                else if ((matFlags & 1024u) != 0u)
                {
                    // Wildfire R159 + R159c: Plain SL Prim Glow does not multiply by diffuse texture alpha;
                    // alpha-blended lamps with dual-source glow write perceptual fbHdrGlowMask via SV_Target1.a.
                    const float glowStr = fbEmissiveBoost;
                    const float glowHdrGain = hasGlowMaskOutput
                        ? (glowStr * 0.45f)
                        : min(glowStr * (2.15f + min(glowStr, 2.5f) * 0.75f), 6.0f);
                    fbGlowAdd = albedo * glowHdrGain;
                    fbHdrGlowMask = max(fbHdrGlowMask, firedodoPerceptualGlowMask(glowStr * 0.95f));
                }
                else if (fbEmissiveBoost > 0.551f)
                {
                    const float excessGlow = fbEmissiveBoost - 0.55f;
                    const float glowHdrGain = hasGlowMaskOutput
                        ? (excessGlow * 0.45f)
                        : min(excessGlow * (2.15f + min(excessGlow, 2.5f) * 0.75f), 6.0f);
                    fbGlowAdd = albedo * glowHdrGain;
                    fbHdrGlowMask = max(fbHdrGlowMask, firedodoPerceptualGlowMask(excessGlow * 0.95f));
                }
            }
            const float fbGlowPeak = max(fbGlowAdd.r, max(fbGlowAdd.g, fbGlowAdd.b));
            fbHdrGlowMask = max(fbHdrGlowMask, saturate((fbGlowPeak - 1.0f) * 0.35f));
            if (!useLinearMeshAlbedo && dot(fbGlowAdd, float3(1.0f, 1.0f, 1.0f)) > 0.0f)
            {
#ifdef FIREDODO_HDR_WORLD_RTV
                lit = firedodoSrgbToLinearRgb(max(lit, 0.0f)) + firedodoSrgbToLinearRgb(max(fbGlowAdd, 0.0f));
                useLinearMeshAlbedo = true;
#else
                lit += fbGlowAdd;
#endif
            }
            else
            {
                lit += fbGlowAdd;
            }
        }

        if (useCoherentA4Pbr && a4ClassicMode && (matFlags & 0x00200000u) == 0u)
        {
            lit *= 1.1f;
        }

        const float camWorldZ = uCameraOriginAndTime.z;
        const float3 fragWorldPos = input.worldCamRel + uCameraOriginAndTime.xyz;
        const float fragWorldZ = fragWorldPos.z;
        const float waterHeightZ = firedodoResolveWaterHeightAtWorldXY(fragWorldPos.xy);
        const bool camDryExcl = isCameraInWaterExclusion();
#ifdef FIREDODO_SM66_BINDLESS
        const bool allowSubmergedFragFog = ((uPunctualAndWaveBCounts.w & 2u) == 0u) && ((uPassModeAndFlags & 16384u) == 0u);
#else
        const bool allowSubmergedFragFog = true;
#endif
        float3 uwFogLin = float3(0.0f, 0.0f, 0.0f);
        float uwKd = 0.0f, uwKdAbove = 0.0f, uwKs = 0.0f, uwE0 = 0.0f;
        bool camUnderwater = false;
        firedodoResolveStockWaterFogParams(uwFogLin, uwKd, uwKdAbove, uwKs, uwE0, camUnderwater);
        camUnderwater = camUnderwater && !camDryExcl;
        const bool applyUwHere = !camDryExcl &&
            ((camUnderwater && fragWorldZ <= waterHeightZ) ||
             (!camUnderwater && allowSubmergedFragFog && fragWorldZ < waterHeightZ - 0.03f));
        if (applyUwHere)
        {
            const float rayDirZ = input.worldCamRel.z * invCamDist;
            float waterPathLen = dist;
            float activeKd = uwKd;
            float activeE0 = uwE0;
            if (!camUnderwater)
            {
                const float subFrac = saturate((waterHeightZ - fragWorldZ) / max(camWorldZ - fragWorldZ, 1e-4f));
                waterPathLen = dist * subFrac;
                activeKd = uwKdAbove;
                activeE0 = 0.0f;
            }
            const bool useOpaquePow17 = (outAlpha >= 0.999f) && ((matFlags & 16u) == 0u);
            float3 litLin = useLinearMeshAlbedo ? max(lit, 0.0f) : firedodoSrgbToLinearRgb(max(lit, 0.0f));
            litLin = firedodoApplyStockWaterFogStepLinear(litLin, waterPathLen, rayDirZ, uwFogLin, activeKd, uwKs, activeE0, useOpaquePow17);
            if (useLinearMeshAlbedo)
            {
                lit = litLin;
            }
            else
            {
#ifdef FIREDODO_HDR_WORLD_RTV
                firedodoApplySoftParticleFade(softParticleFade, litLin, outAlpha, fbHdrGlowMask);
                outHdrGlowMask = saturate(fbHdrGlowMask);
                return float4(firedodoSanitizeHdrRgb(litLin), writeHdrGlowToAlpha ? outHdrGlowMask : outAlpha);
#else
                lit = firedodoLinearToSrgbRgb(litLin);
#endif
            }
        }
        else if (!camUnderwater && (matFlags & 0x00200000u) == 0u && camDistSq > 25600.0f && uMaterialParams.w <= 0.5f && (!useCoherentA4Pbr || a4ClassicMode))
        {
            const float fogDist = dist - 160.0f;
            const float fogFactor = saturate(1.0f - exp(-fogDist * 0.0020f * clamp(uEepSkyHorizonAndHaze.w, 0.25f, 2.5f)));
            float3 hazeRgb;
            if (useCoherentA4Pbr)
            {
                const float3 a4Sunlight = uPbrSelectedLightAndClassicMode.xyz;
                const float3 a4Ambient = uPbrAmbientAndCloudShadow.xyz;
                const float a4CloudShadow = saturate(uPbrAmbientAndCloudShadow.w);
                const float3 a4BlueDensity = uPbrBlueDensityAndHazeDensity.xyz;
                const float a4HazeDensity = uPbrBlueDensityAndHazeDensity.w;
                const float a4SunScale = uPbrScalesAndDensity.x;
                const float a4AmbScale = uPbrScalesAndDensity.y;
                const float a4DensityMult = uPbrScalesAndDensity.z;
                const float a4MaxY = max(uPbrScalesAndDensity.w, 1.0f);
                const float a4LightnormY = uPbrSelectedWorldLightAndLightnormY.w;
                const float3 lightAtten = (a4BlueDensity + a4HazeDensity * 0.25f) * (a4DensityMult * a4MaxY);
                const float aboveHorizonFactor = 1.0f / max(1e-6f, a4LightnormY);
                const float3 tmpAmbient = a4Ambient + (1.0f - a4Ambient) * (a4CloudShadow * 0.5f);
                const float3 linAmbSky = firedodoSrgbToLinearRgb(max(tmpAmbient, 0.0f)) * a4AmbScale;
                const float3 linSunSky = firedodoSrgbToLinearRgb(max(a4Sunlight * exp(-lightAtten * aboveHorizonFactor), 0.0f)) * a4SunScale;
                hazeRgb = linAmbSky * 0.95f + linSunSky * 0.08f;
            }
            else
            {
                hazeRgb = useLinearMeshAlbedo ? firedodoSrgbToLinearRgb(saturate(uEepSkyHorizonAndHaze.xyz)) : uEepSkyHorizonAndHaze.xyz;
            }
            lit = lerp(lit, hazeRgb, fogFactor * 0.14f);
        }
#ifdef FIREDODO_HDR_WORLD_RTV
        float3 fbFinalHdr = useLinearMeshAlbedo ? firedodoSanitizeHdrRgb(lit) : firedodoSrgbToLinearRgb(saturate(lit));
        firedodoApplySoftParticleFade(softParticleFade, fbFinalHdr, outAlpha, fbHdrGlowMask);
        outHdrGlowMask = saturate(fbHdrGlowMask);
        const float fbOutHdrAlpha = writeHdrGlowToAlpha ? outHdrGlowMask : outAlpha;
        return float4(firedodoSanitizeHdrRgb(fbFinalHdr), fbOutHdrAlpha);
#elif defined(FIREDODO_PBR_SDR_COLOR) && defined(FIREDODO_SDR_WORLD_RTV)
        float3 mapped = saturate(lit);
        if (!isGltfPbr) mapped = firedodoSdrDecodeRgb(mapped);
        firedodoApplySoftParticleFade(softParticleFade, mapped, outAlpha, fbHdrGlowMask);
        return float4(mapped, outAlpha);
#else
        float3 mapped = isGltfPbr ? firedodoLinearToSrgbRgb(lit) : saturate(lit);
        firedodoApplySoftParticleFade(softParticleFade, mapped, outAlpha, fbHdrGlowMask);
        return float4(mapped, outAlpha);
#endif
    }
)") + std::string(R"(
#ifdef FIREDODO_ALPHA_UNLIT_FAST
    return float4(0.0f, 0.0f, 0.0f, 0.0f);
#else
    const float resolvedAlphaCutoff = uTexCoordScaleBias.z;
    // Only alpha-blend / 2-pass hair / hashed-alpha rigged cards use two-sided card lighting & CSM fallback;
    // solid BoM alpha-masked rigged bodies match opaque addons identically (DXR shadows, GTAO, SSS, NdotL).
#ifdef FIREDODO_ALPHA_NO_RIGGED
    const bool isRiggedTwoSidedCard = false;
#else
    const bool isRiggedTwoSidedCard = ((matFlags & 128u) != 0u) &&
        ((matFlags & (16u | 256u | 512u | 16384u)) != 0u);
#endif
    float3 geomN = normalize(input.normalWS);
    float3 N = geomN;
    float camDistSq = dot(input.worldCamRel, input.worldCamRel);
    float invCamDist = rsqrt(max(camDistSq, 1e-8f));
    float3 V = -input.worldCamRel * invCamDist;
#ifdef FIREDODO_SM66_BINDLESS
    if ((uPassModeAndFlags & 262144u) != 0u &&
        dot(uPlanarMirrorPlaneAndActive.xyz, uPlanarMirrorPlaneAndActive.xyz) > 0.25f)
    {
        float3 reflVec = (-2.0f * uPlanarMirrorPlaneAndActive.w * uPlanarMirrorPlaneAndActive.xyz) - input.worldCamRel;
        V = reflVec * rsqrt(max(dot(reflVec, reflVec), 1e-8f));
    }
#endif
    {
#ifdef FIREDODO_SM66_BINDLESS
        const FiredodoGpuDrawPacket normPkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
        const float worldDet = dot(cross(normPkt.worldRow0.xyz, normPkt.worldRow1.xyz), normPkt.worldRow2.xyz);
        const bool mirrorPassFlipped = ((uPassModeAndFlags & 262144u) != 0u);
        const bool effFrontInput = mirrorPassFlipped ? !isFrontFace : isFrontFace;
#else
        const float worldDet = 1.0f;
        const bool effFrontInput = isFrontFace;
#endif
        geomN = firedodoOrientLitNormal(geomN, V, dSurfPosDx, dSurfPosDy, effFrontInput, worldDet, 0.04f);
        N = geomN;
    }
#ifdef FIREDODO_ALPHA_NO_MIRROR
    const bool isExplicitMirrorFrag = false;
#elif defined(FIREDODO_SM66_BINDLESS)
    const bool hasActivePlanarPlane = ((uPassModeAndFlags & 262144u) == 0u) &&
        (dot(uPlanarMirrorPlaneAndActive.xyz, uPlanarMirrorPlaneAndActive.xyz) > 0.5f);
    const bool isExplicitMirrorFrag = ((matFlags & 0x00400000u) != 0u) && ((matFlags & 128u) == 0u) && !isTerrainMat &&
        ((uPassModeAndFlags & 262144u) == 0u) &&
        (!hasActivePlanarPlane ||
         ((abs(dot(uPlanarMirrorPlaneAndActive.xyz, input.worldCamRel) + uPlanarMirrorPlaneAndActive.w) <= 0.48f) &&
          (dot(geomN, normalize(uPlanarMirrorPlaneAndActive.xyz)) > 0.65f)));
#else
    const bool isExplicitMirrorFrag = ((matFlags & 0x00400000u) != 0u) && ((matFlags & 128u) == 0u) && !isTerrainMat;
#endif

    bool isPbrMat = isGltfPbr || ((matFlags & 2u) != 0u);
    float roughness = saturate(uMaterialParams.x);
    float metallic = saturate(uMaterialParams.y);
    float emissiveBoost = max(uMaterialParams.z, 0.0f);
    float aoFactor = 1.0f;
    float3 specTint = uBaseColorFactor.rgb;
    float legacyGloss = saturate(1.0f - roughness);
    float legacyEnvIntensity = metallic;
    float2 detailUv = baseUv;
#if defined(FIREDODO_PBR_ROLE_UV) || defined(FIREDODO_SM66_BINDLESS)
    const bool hasRoleUvXform = ((matFlags & 262144u) != 0u);
    float2 normUv = isTerrainMat
        ? baseUv
        : ((!isGltfPbr && hasRoleUvXform) ? input.ormUv : (baseUv * uTexCoordScaleBias.xy));
    const float2 specUv = (!isGltfPbr && hasRoleUvXform) ? input.emissiveUv : detailUv;
    const float2 ormUv = (isGltfPbr && hasRoleUvXform) ? input.ormUv : detailUv;
    const float2 emissiveUv = (isGltfPbr && hasRoleUvXform) ? input.emissiveUv : detailUv;
#else
    float2 normUv = isTerrainMat ? baseUv : (baseUv * uTexCoordScaleBias.xy);
    const float2 specUv = detailUv;
    const float2 ormUv = detailUv;
    const float2 emissiveUv = detailUv;
#endif
    const float2 dDetailUvDx = ddx(detailUv);
    const float2 dDetailUvDy = ddy(detailUv);
    const float2 dNormUvDx = ddx(normUv);
    const float2 dNormUvDy = ddy(normUv);
    const float2 dSpecUvDx = ddx(specUv);
    const float2 dSpecUvDy = ddy(specUv);
    const float2 dOrmUvDx = ddx(ormUv);
    const float2 dOrmUvDy = ddy(ormUv);
    const float2 dEmissiveUvDx = ddx(emissiveUv);
    const float2 dEmissiveUvDy = ddy(emissiveUv);
    const float3 dWorldPosDx = ddx(input.worldCamRel);
    const float3 dWorldPosDy = ddy(input.worldCamRel);
    float camDist = camDistSq * invCamDist;
    float detailUvFootprint = max(length(dDetailUvDx), length(dDetailUvDy));
    float distDetailFade = 1.0f - saturate((camDist - 12.0f) * 0.025f);
    float footprintDetailFade = 1.0f - saturate((detailUvFootprint - 0.012f) * 28.0f);
    float combinedDetailWeight = distDetailFade * footprintDetailFade;

    bool hasTerrainSplat4 = false;
#if defined(FIREDODO_SM66_BINDLESS) && !defined(FIREDODO_ALPHA_PASS_ONLY)
    if (isTerrainMat)
    {
        float3 splatLin = albedo;
        float3 splatSrgb = classifierAlbedo;
        bool splatRegionPbr = false;
        if (firedodoEvaluateBindlessTerrainSplat4(
                input.worldCamRel,
                dWorldPosDx.xy,
                dWorldPosDy.xy,
                input.color,
                geomN,
                camDist,
                splatLin,
                splatSrgb,
                N,
                roughness,
                metallic,
                aoFactor,
                splatRegionPbr))
        {
            hasTerrainSplat4 = true;
            isGltfPbr = splatRegionPbr;
            isPbrMat = splatRegionPbr;
#ifdef FIREDODO_HDR_WORLD_RTV
            useLinearMeshAlbedo = isGltfPbr || hasLiveA4Sky || hasPunctualLights;
#else
            useLinearMeshAlbedo = isGltfPbr;
#endif
            classifierAlbedo = splatSrgb;
            albedo = useLinearMeshAlbedo ? splatLin : splatSrgb;
            specTint = float3(1.0f, 1.0f, 1.0f);
            legacyGloss = saturate(1.0f - roughness);
            legacyEnvIntensity = 0.0f;
            emissiveBoost = 0.0f;
        }
    }
#endif

#if defined(FIREDODO_SM66_BINDLESS) || defined(FIREDODO_PBR_EMISSIVE_RGB)
    const float3 legacySpecColor = (!isGltfPbr && uPbrEmissiveRgb.w < -0.5f)
        ? saturate(uPbrEmissiveRgb.rgb)
        : float3(1.0f, 1.0f, 1.0f);
#else
    const float3 legacySpecColor = float3(1.0f, 1.0f, 1.0f);
#endif
    if (!hasTerrainSplat4)
    {
        if ((matFlags & 2u) != 0u)
        {
            // Second Life glTF packed ORM (R = Occlusion, G = Roughness, B = Metallic; R = 1.0 when unauthored)
            float4 ormSample = firedodoSampleOrmWrap(ormUv, dOrmUvDx, dOrmUvDy);
            if (isGltfPbr && !isTerrainMat)
            {
                aoFactor = saturate(ormSample.r);
                roughness = saturate(roughness * ormSample.g);
            }
            else
            {
                if ((matFlags & 64u) != 0u)
                {
                    float aoStrength = 0.72f * (0.25f + 0.75f * combinedDetailWeight);
                    aoFactor = lerp(1.0f, saturate(ormSample.r), aoStrength);
                }
                roughness = isGltfPbr ? saturate(roughness * ormSample.g) : clamp(roughness * ormSample.g, 0.04f, 1.0f);
            }
            const float ormMetal = saturate(ormSample.b);
            const bool isDaeOrmAlphaMir = isExplicitMirrorFrag && isGltfPbr && (outAlpha <= 0.26f) && (uMaterialParams.y < 0.05f) && (ormMetal >= 0.50f);
            metallic = isDaeOrmAlphaMir ? ormMetal : saturate(metallic * ormMetal);
        }
        else if ((matFlags & 4096u) != 0u)
        {
            // PBR material declares a MetallicRoughness texture that has not finished uploading yet;
            // fallback to non-metallic dielectric so default scalar metallicFactor=1.0 does not turn the object into a dark mirror.
            metallic = 0.0f;
            roughness = clamp(roughness, 0.08f, 0.85f);
        }
        else if ((matFlags & 8u) != 0u)
        {
            // Paket 3: OpenGL materialF.glsl:272,360: spec.rgb *= specular_color.rgb; env = env_intensity * spec.a (never glossiness!).
            float4 specSample = firedodoSampleOrmWrap(specUv, dSpecUvDx, dSpecUvDy);
            specTint = specSample.rgb * legacySpecColor;
            legacyEnvIntensity = saturate(legacyEnvIntensity * specSample.a);
            metallic = 0.0f;
        }
        else if (!isPbrMat)
        {
            specTint = legacySpecColor;
            metallic = 0.0f;
        }
    }

    const float matAoFactor = aoFactor;
    float shadowOverlayW = 0.0f;
    float riggedDecalW = 0.0f;
#ifdef FIREDODO_OPAQUE_MASK_PASS_ONLY
    const float coplanarOpaqueW = 0.0f;
#else
    const float coplanarOpaqueW = isParticle
        ? 0.0f
        : firedodoComputeCoplanarOpaqueOverlayWeight(
            input.positionCS.xy,
            input.worldCamRel,
            shadowOverlayW,
            riggedDecalW,
            (input.positionCS.w > 1e-6f) ? rcp(input.positionCS.w) : 0.0f,
            camDist);
#endif
    const bool isNonRiggedWorldOverlayAo = ((matFlags & 128u) == 0u) && !isRiggedTwoSidedCard && !isParticle;
    const float effGtaoOverlayW = isNonRiggedWorldOverlayAo
        ? max(coplanarOpaqueW, shadowOverlayW)
        : (isRiggedTwoSidedCard ? riggedDecalW : coplanarOpaqueW);
    const float rawGtaoAo = (effGtaoOverlayW > 1e-4f)
        ? firedodoSampleScreenGtao(input.positionCS.xy, effGtaoOverlayW)
        : (isRiggedTwoSidedCard ? 1.0f : firedodoSampleScreenGtao(input.positionCS.xy));
#ifdef FIREDODO_SM66_BINDLESS
    const bool isRiggedSurfLit =
        ((gDrawPackets[gFiredodoActiveDrawPacketIndex].metaPacked.z >> 30u) >= 2u) ||
        ((matFlags & 128u) != 0u);
#else
    const bool isRiggedSurfLit = ((matFlags & 128u) != 0u);
#endif
    // Match lit_bindless.cpp: protect rigged avatar skin/body/head/hair/clothing from XeGTAO crevice crush.
    const float gtaoAo = isRiggedSurfLit ? max(rawGtaoAo, 0.58f) : rawGtaoAo;
    aoFactor = matAoFactor * gtaoAo;

    float smoothness = saturate(1.0f - roughness);
    const bool isSmoothHorizontalPond = false;

    float specAaNormalMapVar = 0.0f;
    if (!hasTerrainSplat4 && (matFlags & 1u) != 0u)
    {
        const bool hasAuthoredTextureAnimation = (matFlags & 8192u) != 0u;
        // Mesh UVs already include authored animation, including the selected atlas cell.
        const float4 normSample = firedodoSampleNormalWrap(normUv, dNormUvDx, dNormUvDy);
        float2 normSampleXY = normSample.xy * 2.0f - 1.0f;
        if (!isGltfPbr)
        {
            // Paket 3: SL legacy Blinn-Phong normal maps carry glossiness in alpha (materialF.glsl:249).
            legacyGloss = saturate(legacyGloss * normSample.a);
            roughness = saturate(1.0f - legacyGloss);
            smoothness = saturate(1.0f - roughness);
        }
        if (isGltfPbr &&
            (uPunctualAndWaveBCounts.w & 262144u) != 0u &&
#ifdef FIREDODO_SM66_BINDLESS
            (uPassModeAndFlags & 262144u) == 0u &&
#endif
            roughness >= 0.35f &&
            roughness < 0.72f &&
            camDist <= 20.0f &&
            firedodoHasNonDefaultNormalMap())
        {
            float2 normDim = firedodoGetNormalDimensions();
            float fpTex = max(length(dNormUvDx * normDim), length(dNormUvDy * normDim));
            const float minFpTex = 1.75f;
            if (fpTex > minFpTex && (normDim.x > 32.0f || normDim.y > 32.0f))
            {
                float2 invNormDim = 1.0f / max(normDim, float2(1.0f, 1.0f));
                float2 t0 = firedodoSampleNormalLevel0(normUv).xy * 2.0f - 1.0f;
                float2 t1 = firedodoSampleNormalLevel0(normUv + float2( 2.0f,  0.0f) * invNormDim).xy * 2.0f - 1.0f;
                float2 t2 = firedodoSampleNormalLevel0(normUv + float2( 0.0f,  2.0f) * invNormDim).xy * 2.0f - 1.0f;
                float2 t3 = firedodoSampleNormalLevel0(normUv + float2(-2.0f,  2.0f) * invNormDim).xy * 2.0f - 1.0f;
                float2 t4 = firedodoSampleNormalLevel0(normUv + float2( 1.3f, -2.7f) * invNormDim).xy * 2.0f - 1.0f;
                float2 tMean = (t0 + t1 + t2 + t3 + t4) * 0.2f;
                float2 d0 = t0 - tMean, d1 = t1 - tMean, d2 = t2 - tMean, d3 = t3 - tMean, d4 = t4 - tMean;
                float tapVar = (dot(d0, d0) + dot(d1, d1) + dot(d2, d2) + dot(d3, d3) + dot(d4, d4)) * 0.2f;
                float fpWeight = clamp((fpTex - 1.75f) * 0.75f, 0.0f, 2.0f);
                specAaNormalMapVar = (isGltfPbr && roughness >= 0.35f) ? (tapVar * fpWeight * 0.55f) : 0.0f;
            }
        }
        float normZ = sqrt(saturate(1.0f - dot(normSampleXY, normSampleXY)));
        float3 nSample = normalize(float3(normSampleXY, max(normZ, 0.05f)));
)") + std::string(R"(
        if (dot(nSample.xy, nSample.xy) > 1e-5f)
        {
            bool usedSmoothVertexTangent = false;
#ifdef FIREDODO_SM66_BINDLESS
            if (!isTerrainMat && (isGltfPbr || !hasRoleUvXform) && abs(input.tangentWS.w) > 0.5f)
            {
                float3 vT = input.tangentWS.xyz - N * dot(input.tangentWS.xyz, N);
                const float vTLenSq = dot(vT, vT);
                if (vTLenSq > 1e-8f && isfinite(vTLenSq))
                {
                    vT *= rsqrt(vTLenSq);
                    const float nFlippedSign = (dot(N, input.normalWS) < 0.0f) ? -1.0f : 1.0f;
                    const float scaleUSign = (uTexCoordScaleBias.x < 0.0f) ? -1.0f : 1.0f;
                    const float scaleVSign = (uTexCoordScaleBias.y < 0.0f) ? -1.0f : 1.0f;
                    const float3 vB = cross(N, vT) * (input.tangentWS.w * nFlippedSign * scaleVSign);
                    const float3 perturbedN = N * nSample.z + (vT * scaleUSign) * nSample.x + vB * nSample.y;
                    const float pLenSq = dot(perturbedN, perturbedN);
                    if (pLenSq > 1e-6f && isfinite(pLenSq))
                    {
                        N = perturbedN * rsqrt(pLenSq);
                        const float nvPerturbed = dot(N, V);
                        if (nvPerturbed < 0.02f)
                        {
                            const float3 projN = N - V * (nvPerturbed - 0.02f);
                            const float projLenSq = dot(projN, projN);
                            N = (projLenSq > 1e-8f && isfinite(projLenSq)) ? (projN * rsqrt(projLenSq)) : geomN;
                        }
                    }
                    usedSmoothVertexTangent = true;
                }
            }
#endif
            if (!usedSmoothVertexTangent)
            {
                float3 dPosDx = dWorldPosDx;
                float3 dPosDy = dWorldPosDy;
                float2 dUvDx = dNormUvDx;
                float2 dUvDy = dNormUvDy;
                float3 dp2perp = cross(dPosDy, N);
                float3 dp1perp = cross(N, dPosDx);
                float3 T = dp2perp * dUvDx.x + dp1perp * dUvDy.x;
                float3 B = dp2perp * dUvDx.y + dp1perp * dUvDy.y;
                float tLenSq = dot(T, T);
                float bLenSq = dot(B, B);
                float maxTB = max(tLenSq, bLenSq);
                const bool isNonTerrainMesh = !isTerrainMat;
                // A small atlas cell or a close camera can give a valid frame with very small screen-space derivatives;
                // guard subnormal underflow so rsqrt(maxTB) never overflows to INF/NaN on grazing PBR alpha decals.
                const bool hasUsableFrame = (hasAuthoredTextureAnimation || isNonTerrainMesh)
                    ? (maxTB > 1e-34f && isfinite(maxTB))
                    : (maxTB > 1e-10f);
                if (hasUsableFrame)
                {
                    float invMax = rsqrt(maxTB);
                    float invT = (isNonTerrainMesh && tLenSq > maxTB * 1e-6f) ? rsqrt(tLenSq) : invMax;
                    float invB = (isNonTerrainMesh && bLenSq > maxTB * 1e-6f) ? rsqrt(bLenSq) : invMax;
                    const float chartOrientation = (isNonTerrainMesh &&
                        dot(geomN, cross(dPosDx, dPosDy)) < 0.0f) ? -1.0f : 1.0f;
                    float3 perturbedN = N * nSample.z + (T * (nSample.x * invT) + B * (nSample.y * invB)) * chartOrientation;
                    float pLenSq = dot(perturbedN, perturbedN);
                    if (pLenSq > 1e-6f && isfinite(pLenSq))
                    {
                        N = perturbedN * rsqrt(pLenSq);
                        // Wildfire R158: Keep normal-mapped grazing PBR rims inside the front view hemisphere.
                        const float nvPerturbed = dot(N, V);
                        if (nvPerturbed < 0.02f)
                        {
                            const float3 projN = N - V * (nvPerturbed - 0.02f);
                            const float projLenSq = dot(projN, projN);
                            N = (projLenSq > 1e-8f && isfinite(projLenSq)) ? (projN * rsqrt(projLenSq)) : geomN;
                        }
                    }
                }
            }
        }
    }

    // Glass is a matter of the material. Rain makes sand as smooth as a pane, but no one sees through it for that.
    const bool isGlassMaterial = isGltfPbr
        ? (metallic < 0.30f && roughness < 0.30f)
        : (legacyEnvIntensity >= 0.22f || legacyGloss >= 0.52f);
#ifdef FIREDODO_FUR_SHELL_PASS
    // FurShell material eligibility also depends on authored surface matte/gloss properties, not rain wetness.
    const float furAuthoredRoughness = roughness;
    const float furAuthoredLegacyGloss = legacyGloss;
    const float furAuthoredLegacyEnv = legacyEnvIntensity;
#endif

#ifdef FIREDODO_ALPHA_NO_RIGGED
    const uint skinClass = 0u;
#else
    const uint skinClass = firedodoGetSkinClass(matFlags);
#endif
    float weatherWetAmt = 0.0f;
    float envFromRain = 0.0f; // the part of legacyEnvIntensity that is a film of rain
    bool weatherIsRiggedAvatar = false;
    if ((uPunctualAndWaveBCounts.w & 67108864u) != 0u && skinClass != 3u)
    {
#ifdef FIREDODO_SM66_BINDLESS
        const uint weatherMeta2 = gDrawPackets[gFiredodoActiveDrawPacketIndex].metaPacked.z;
        weatherIsRiggedAvatar =
            ((weatherMeta2 >> 30u) >= 2u) ||
            ((weatherMeta2 & 268435456u) != 0u) ||
            ((matFlags & 128u) != 0u);
#else
        weatherIsRiggedAvatar = ((matFlags & 128u) != 0u);
#endif
        const uint weatherAvatarSkinClass = (skinClass != 0u)
            ? skinClass
            : ((weatherIsRiggedAvatar && ((matFlags & 128u) == 0u)) ? 2u : 0u);
        const bool weatherGlassCandidate =
            (!weatherIsRiggedAvatar) && (!isParticle) &&
            ((matFlags & 16u) != 0u) && ((matFlags & 1024u) == 0u) &&
            (emissiveBoost < 0.20f);
        firedodoApplyWeatherSurfacePbr(
            input.worldCamRel + uCameraOriginAndTime.xyz,
            geomN,
            V,
            camDistSq * invCamDist,
            weatherIsRiggedAvatar,
            isExplicitMirrorFrag,
            weatherGlassCandidate,
            useLinearMeshAlbedo,
            metallic,
            albedo,
            roughness,
            N,
            outAlpha,
            weatherWetAmt,
            weatherAvatarSkinClass);
        if (weatherWetAmt > 0.01f)
        {
            smoothness = saturate(1.0f - roughness);
            legacyGloss = max(legacyGloss, smoothness * sqrt(saturate(weatherWetAmt)));
            envFromRain = max(weatherWetAmt * 0.28f - legacyEnvIntensity, 0.0f);
            legacyEnvIntensity += envFromRain;
        }
    }

    const float3 specAaDndu = ddx(N);
    const float3 specAaDndv = ddy(N);

    // The faint shine of bare skin, dual-lobe complement on authored/PBR skin, and velvety peach-fuzz sheen.
    float skinGloss = 0.0f;
    float skinEnvGlossWeight = 0.0f;
    float skinGlossVar = 0.0f;
    float3 skinGlossN = N;
    float skinSheenWeight = 0.0f;
    float skinDiffuseSoftness = 0.0f;
    const float skinCurvature = saturate(length(fwidth(geomN)) / max(length(fwidth(input.worldCamRel)), 1e-4f) * 0.045f);
    float3 hairTangent = float3(0.0f, 0.0f, -1.0f);
    float3 hairSmoothN = normalize(lerp(geomN, N, 0.35f));
    float hairStrandShift = 0.0f;
    float hairStrandRidge = 1.0f;
    float3 hairFilteredLinAlb = float3(0.0f, 0.0f, 0.0f);
    bool hasHairFilteredAlb = false;
    float hairAnisoStrength = 0.0f;
    float hairProtectW = 0.0f;
    uint hairClass = 0u;
)") + std::string(R"(
    bool furShellActive = false;
#ifdef FIREDODO_SM66_BINDLESS
#ifdef FIREDODO_FUR_SHELL_PASS
    float furEffStr = 0.0f;
    float furHeightH = 0.5f;
    float furRootAo = 1.0f;
    float furSheenRough = 0.58f;
    float furSleekHint = 0.0f;
    float3 furBaseLinAlb = float3(0.0f, 0.0f, 0.0f);
    const bool furIsBlendedAlpha = ((uPassModeAndFlags & 0xFFu) >= 4u);
    const bool furIsAlphaOrMaskSurf =
        furIsBlendedAlpha || ((matFlags & (16u | 16384u)) != 0u) || (resolvedAlphaCutoff > 0.0f) || (outAlpha < 0.995f);
    [branch]
    if (firedodoIsFurShell(matFlags) &&
        (uSkinDetailParams.z > 1e-3f) &&
        !isParticle &&
        !isTerrainMat &&
        !isExplicitMirrorFrag &&
        (skinClass != 1u) &&
        ((uPassModeAndFlags & 262144u) == 0u) &&
        furIsAlphaOrMaskSurf)
    {
        const float furMatGate = isGltfPbr
            ? ((1.0f - smoothstep(0.20f, 0.35f, metallic)) * smoothstep(0.28f, 0.42f, furAuthoredRoughness))
            : ((1.0f - smoothstep(0.55f, 0.72f, furAuthoredLegacyGloss)) * (1.0f - smoothstep(0.28f, 0.42f, furAuthoredLegacyEnv)));
        const float furStrength = clamp(uSkinDetailParams.z, 0.0f, 2.0f) * furMatGate;
        if (furStrength > 1e-3f)
        {
            furShellActive = true;
            furEffStr = furStrength;
            const uint furTier = firedodoGetFurShellTier(matFlags);
            const float tierH = firedodoFurShellTierThicknessM(furTier);
            const float cellM = firedodoFurShellTierCellM(furTier);
            float furIsSil = 0.0f;
            const float furVertFactorAlpha = saturate(input.color.a * uBaseColorFactor.a);
            const float furAuthoredAlpha = saturate(
                furIsBlendedAlpha ? min(outAlpha, texAlpha * furVertFactorAlpha) : (texAlpha * furVertFactorAlpha));
            furHeightH = firedodoComputeFurShellHeight(
                input.positionCS.xy, input.worldCamRel, geomN, tierH, furAuthoredAlpha, furIsSil);
            float3 furMidTexRgb = rawFilteredBaseRgb;
            float furMidBlend = 0.0f;
            float3 furNormOff = float3(0.0f, 0.0f, 0.0f);
            firedodoEvaluateFurMicrofibersAndParallax(
                input.positionCS.xy, baseUv, dFbBaseUvDx, dFbBaseUvDy,
                dWorldPosDx, dWorldPosDy, geomN, V, camDistSq * invCamDist,
                tierH, cellM, furStrength, furAuthoredAlpha, furVertFactorAlpha,
                furIsBlendedAlpha, furHeightH, outAlpha,
                furMidTexRgb, furMidBlend, furNormOff);
            if (dot(furNormOff, furNormOff) > 1e-8f)
            {
                const float3 nudgedN = N + furNormOff;
                const float nudgedLenSq = dot(nudgedN, nudgedN);
                if (nudgedLenSq > 1e-6f && isfinite(nudgedLenSq))
                {
                    N = nudgedN * rsqrt(nudgedLenSq);
                }
            }
            float3 curFurLin = useLinearMeshAlbedo ? max(albedo, 0.0f) : firedodoSrgbToLinearRgb(max(albedo, 0.0f));
            if (furMidBlend > 1e-3f)
            {
                const float3 midTint = isGltfPbr
                    ? (firedodoSrgbToLinearRgb(max(furMidTexRgb, 0.0f)) * input.color.rgb * max(uBaseColorFactor.rgb, 0.0f))
                    : firedodoSrgbToLinearRgb(max(furMidTexRgb * input.color.rgb * uBaseColorFactor.rgb, 0.0f));
                curFurLin = lerp(curFurLin, max(midTint, 0.0f), furMidBlend);
            }
            furBaseLinAlb = curFurLin;
            furRootAo = firedodoEvalFurRootAo(furHeightH, furStrength);
            const float3 shadedFurLin = firedodoApplyFurMultipleScatterTint(curFurLin, furHeightH, furStrength) * furRootAo;
            albedo = useLinearMeshAlbedo ? shadedFurLin : firedodoLinearToSrgbRgb(shadedFurLin);
            furSheenRough = (furTier <= 1u) ? 0.52f : 0.62f;
            furSleekHint = isGltfPbr
                ? (1.0f - smoothstep(0.42f, 0.72f, furAuthoredRoughness))
                : smoothstep(0.10f, 0.36f, furAuthoredLegacyGloss);
        }
    }
#endif
)") + std::string(R"(
#ifndef FIREDODO_ALPHA_NO_RIGGED
    hairClass = firedodoGetHairClass(matFlags);
    // Smooth non-metallic / non-mirror hair material gate so PBR ORM metallic maps crossing 0.15-0.20
    // (or Blinn gloss maps crossing 0.65) never carve 1-pixel binary dark cracks into hair strands while
    // keeping metallic rose-gold claw clips & jewelry (metallic >= 0.50) strictly at 0.
    const float hairNonMetalGate = isGltfPbr
        ? (1.0f - smoothstep(0.30f, 0.60f, metallic))
        : ((1.0f - smoothstep(0.55f, 0.85f, legacyGloss)) * (1.0f - smoothstep(0.25f, 0.55f, legacyEnvIntensity)));
    const bool hairSolidEligible = (hairClass == 2u) && (hairNonMetalGate > 1e-3f);
    const bool hairCardEligible = (hairClass == 1u) && (hairNonMetalGate > 1e-3f);
    const bool hairSurfaceEligible =
        (hairCardEligible || hairSolidEligible) &&
        (skinClass != 1u) &&
        !isParticle &&
        !isExplicitMirrorFrag &&
        ((uPassModeAndFlags & 262144u) == 0u);
    const bool hairAnisoActive = hairSurfaceEligible && (uSkinLookParams.y > 1e-3f);
    const bool hairNeedCoherence = hairAnisoActive ||
        (hairSurfaceEligible && (hairClass == 2u) && (uDxrPhase2Params.x > 0.5f) && (roughness < 0.22f));
    if (hairSurfaceEligible && (hairClass == 1u))
    {
        hairProtectW = hairNonMetalGate;
    }
    if (hairNeedCoherence)
    {
        const FiredodoGpuDrawPacket hairPkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
        Texture2D<float4> hairTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(hairPkt.srvHeapIndices.x, 32767u))];
        const bool hasHairNormMap = ((matFlags & 1u) != 0u) && (hairPkt.srvHeapIndices.y != 0u) && !hasTerrainSplat4;
        Texture2D<float4> hairNormTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(hairPkt.srvHeapIndices.y, 32767u))];
        SamplerState hairSamp = SamplerDescriptorHeap[NonUniformResourceIndex(firedodoSamplerBankBase() + (hairPkt.metaPacked.x & 7u))];
        const float rawTexLuma = dot(max(rawFilteredBaseRgb, 0.0f), float3(0.2126f, 0.7152f, 0.0722f));
        float hairCoherence = 0.0f;
        float hairAvgLuma = 0.25f;
        hairTangent = firedodoComputeHairStrandTangentAndCoherence(
            hairSmoothN, dWorldPosDx, dWorldPosDy, dFbBaseUvDx, dFbBaseUvDy,
            hairTex, hairSamp, hasHairNormMap, hairNormTex,
            input.tangentWS, input.normalWS, hairCoherence, hairAvgLuma);
        // Solid head meshes require directional hair strands (from albedo or normal map) so smooth caps,
        // helmets, horns, and headphones keep isotropic PBR/RT reflections while glossy fibrous PBR hair
        // smoothly protects its specular luster even on dark black strands and low-roughness highlights.
        hairProtectW = ((hairClass == 2u) ? smoothstep(0.06f, 0.30f, hairCoherence) : 1.0f) * hairNonMetalGate;
        if (hairAnisoActive)
        {
            // Glossy fibrous PBR hair (hairCoherence >= 0.45) keeps full uniform anisotropic luster even
            // where ORM roughness dips below 0.12 on shiny strands; smooth non-fibrous visors stay gated.
            const float solidRoughGate = (hairClass == 2u && isGltfPbr)
                ? lerp(smoothstep(0.02f, 0.12f, roughness), 1.0f, smoothstep(0.25f, 0.45f, hairCoherence))
                : 1.0f;
            const float coherenceGate = (hairClass == 2u)
                ? (smoothstep(0.14f, 0.44f, hairCoherence) * solidRoughGate)
                : 1.0f;
            // Balance Marschner intensity across PBR and legacy Blinn hair so dark/matte Blinn hair
            // retains rich strand contrast instead of chalky haze.
            const float blinnBalance = isGltfPbr ? 0.68f : lerp(0.72f, 0.48f, saturate(legacyGloss));
            hairAnisoStrength = clamp(uSkinLookParams.y, 0.0f, 2.0f) * blinnBalance * coherenceGate * hairNonMetalGate;
            // Use a softly filtered mid-mip luminance for strand ridge/shift so BC1/BC7 block noise and
            // 1-pixel texture grain on dark Blinn hair never speckle the anisotropic Marschner lobes.
            float filteredHairLuma = rawTexLuma;
            uint htw = 0u, hth = 0u, hMips = 1u;
            hairTex.GetDimensions(0u, htw, hth, hMips);
            if (htw >= 16u && hth >= 16u)
            {
                const float hairLumaLod = clamp(float(hMips) - 8.5f, 1.5f, 3.0f);
                const float3 filteredHairTexRgb = max(hairTex.SampleLevel(hairSamp, baseUv, hairLumaLod).rgb, 0.0f);
                filteredHairLuma = dot(filteredHairTexRgb, float3(0.2126f, 0.7152f, 0.0722f));
                const float3 hairTintFactor = max(input.color.rgb * uBaseColorFactor.rgb, 0.0f);
                hairFilteredLinAlb = isGltfPbr
                    ? (firedodoSrgbToLinearRgb(filteredHairTexRgb) * hairTintFactor)
                    : firedodoSrgbToLinearRgb(filteredHairTexRgb * hairTintFactor);
                hasHairFilteredAlb = true;
            }
            const float hairRelStrand = clamp((filteredHairLuma - hairAvgLuma) / max(hairAvgLuma, 0.06f), -1.0f, 1.0f);
            hairStrandShift = hairRelStrand * 0.07f;
            hairStrandRidge = lerp(0.78f, 1.12f, hairRelStrand * 0.5f + 0.5f);
        }
    }
    const bool skinLookCandidate =
        ((matFlags & 128u) != 0u) &&
        (skinClass < 2u) &&
        !furShellActive &&
        !isRiggedTwoSidedCard &&
        !isParticle &&
        (!isGltfPbr || metallic < 0.15f) &&
        ((uSkinLookParams.x > 1e-3f) || (uSkinLookParams.w > 1e-3f) || (uSkinDetailParams.y > 1e-3f)) &&
        (((uPassModeAndFlags & 262144u) == 0u) || ((uPassModeAndFlags & 8388608u) != 0u));
    if (skinLookCandidate)
    {
        const float3 skinLinAlb = useLinearMeshAlbedo ? albedo : firedodoSrgbToLinearRgb(max(albedo, 0.0f));
        const float skinWarmth = firedodoSkinWarmth(skinLinAlb);
        const float skinNonMetal = isGltfPbr ? saturate(1.0f - metallic * 4.0f) : 1.0f;
        const bool skinWarmPass = (skinClass == 1u) || (skinWarmth > 0.55f);
        if (skinWarmPass)
        {
            const FiredodoGpuDrawPacket skinPkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
            Texture2D<float4> skinTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(skinPkt.srvHeapIndices.x, 32767u))];
            SamplerState skinSamp = SamplerDescriptorHeap[NonUniformResourceIndex(firedodoSamplerBankBase() + (skinPkt.metaPacked.x & 7u))];
            const float skinBare = firedodoSkinBareness(
                firedodoSrgbToLinearRgb(rawFilteredBaseRgb),
                firedodoSrgbToLinearRgb(firedodoSkinAround(skinTex, skinSamp, baseUv)));
            const float skinConf = (skinClass == 1u) ? 1.0f : (smoothstep(0.55f, 0.85f, skinWarmth) * 0.65f);
            if ((matFlags & 1u) != 0u && uSkinDetailParams.y > 1e-3f)
            {
                skinDiffuseSoftness = 0.55f * skinConf * skinNonMetal;
            }
            if (uSkinLookParams.x > 1e-3f)
            {
                if (!isGltfPbr)
                {
                    const float bareW = firedodoSkinGlossWeight(skinLinAlb, legacyGloss);
                    const float authoredW = firedodoSkinAuthoredDualLobeWeight(skinLinAlb, legacyGloss);
                    skinGloss = uSkinLookParams.x * (bareW + authoredW) * skinBare * skinConf;
                    // Only bare unglossed skin gets ambient sky oil sheen; authored-gloss & PBR skin keep their own IBL.
                    skinEnvGlossWeight = uSkinLookParams.x * bareW * skinBare * skinConf;
                }
                else if (skinClass == 1u)
                {
                    skinGloss = uSkinLookParams.x * firedodoSkinAuthoredDualLobeWeight(skinLinAlb, 1.0f - roughness) * skinBare * skinNonMetal;
                }
                if (skinGloss > 1e-3f)
                {
                    const float poreAmt = (!isGltfPbr && (matFlags & 1u) == 0u) ? 1.0f : 0.45f;
                    skinGlossN = firedodoSkinPoreNormal(
                        N, dWorldPosDx, dWorldPosDy, baseUv, dFbBaseUvDx, dFbBaseUvDy, poreAmt, skinGlossVar);
                    skinGlossVar += min((dot(specAaDndu, specAaDndu) + dot(specAaDndv, specAaDndv)) * 0.25f, 0.18f);
                }
            }
            if (uSkinLookParams.w > 1e-3f)
            {
                const float dryFactor = 1.0f - saturate(weatherWetAmt * 1.4f);
                skinSheenWeight = uSkinLookParams.w * skinBare * dryFactor * skinNonMetal *
                    ((skinClass == 1u) ? lerp(0.55f, 1.0f, skinWarmth) : (skinConf * 0.85f));
            }
        }
    }
#endif // !FIREDODO_ALPHA_NO_RIGGED
#endif
    const float3 skinDiffN = (skinDiffuseSoftness > 1e-3f)
        ? firedodoSkinDiffuseNormal(geomN, N, skinDiffuseSoftness)
        : ((hairClass == 1u && hairAnisoStrength > 1e-3f)
            ? normalize(lerp(N, normalize(N + float3(0.0f, 0.0f, 0.18f)), 0.14f * saturate(hairAnisoStrength)))
            : N);
)") + std::string(R"(
    const float preSpecAaRoughness = roughness;
    float specAaEnvFilter = 0.0f;
    float3 specAaFilteredN = N;
    if (isGltfPbr && (uPunctualAndWaveBCounts.w & 262144u) != 0u)
    {
        const float aaRough = firedodoApplySpecularAA(roughness, specAaDndu, specAaDndv, specAaNormalMapVar);
        roughness = (weatherWetAmt > 0.01f)
            ? lerp(aaRough, min(aaRough, preSpecAaRoughness + 0.04f), saturate(weatherWetAmt * 0.90f))
            : aaRough;
        smoothness = saturate(1.0f - roughness);
        specAaEnvFilter = saturate((roughness - preSpecAaRoughness) * 0.75f) * (1.0f - saturate(weatherWetAmt * 0.85f));
    }

#ifdef FIREDODO_SM66_BINDLESS
    // Legacy environment reflections use the authored environment mask independently of direct-light gloss.
    const float legacyPlanarEnvWeight = (isExplicitMirrorFrag && !isPbrMat && (matFlags & 8u) != 0u)
        ? legacyEnvIntensity : 0.0f;
    const float planarSampleRoughness = legacyPlanarEnvWeight > 0.0f ? 0.0f : roughness;
#endif
    float3 emissiveTexRgb = float3(0.0f, 0.0f, 0.0f);
    float hdrGlowMask = 0.0f;
    float legacyEmissiveMask = (!isGltfPbr && ((matFlags & 0x00100000u) != 0u)) ? 1.0f : 0.0f;
    if (isGltfPbr)
    {
#if defined(FIREDODO_PBR_EMISSIVE_RGB) || defined(FIREDODO_SM66_BINDLESS)
#ifdef FIREDODO_SM66_BINDLESS
        const bool pbrEmissiveRgbActive = isBindlessPbrEmissiveRgbActive();
#else
        const bool pbrEmissiveRgbActive = true;
#endif
        if (pbrEmissiveRgbActive && (matFlags & 32768u) != 0u)
        {
            if (uPbrEmissiveRgb.w == 4.0f)
            {
                const float3 pbrTeEm = max(uPbrEmissiveRgb.rgb, 0.0f);
                const float pbrTePeak = max(pbrTeEm.r, max(pbrTeEm.g, pbrTeEm.b));
                const float pbrTeGain = hasGlowMaskOutput ? 0.45f : clamp(2.15f + min(pbrTePeak, 2.5f) * 0.75f, 2.15f, 4.0f);
                emissiveTexRgb = pbrTeEm * pbrTeGain;
                hdrGlowMask = max(hdrGlowMask, firedodoPerceptualGlowMask(pbrTePeak * 0.85f));
            }
            else if (uPbrEmissiveRgb.w == 3.0f)
            {
                const float3 pbrTeEm = max(uPbrEmissiveRgb.rgb, 0.0f);
                const float pbrTePeak = max(pbrTeEm.r, max(pbrTeEm.g, pbrTeEm.b));
                const float pbrTeGain = hasGlowMaskOutput ? 0.45f : clamp(2.15f + min(pbrTePeak, 2.5f) * 0.75f, 2.15f, 4.0f);
                emissiveTexRgb = firedodoSrgbToLinearRgb(rawFilteredBaseRgb) * pbrTeEm * pbrTeGain;
                hdrGlowMask = max(hdrGlowMask, firedodoPerceptualGlowMask(pbrTePeak * 0.85f));
            }
            else if (uPbrEmissiveRgb.w > 1.5f)
            {
                // Authored emissive texture: decode filtered UNORM sample before linear RGB factor;
                // emit zero while texture is pending so solid factor never floods unmapped texels.
                if ((matFlags & 4u) != 0u)
                {
                    float3 emSample = firedodoSampleEmissiveWrap(emissiveUv, dEmissiveUvDx, dEmissiveUvDy).rgb;
                    emissiveTexRgb = firedodoSrgbToLinearRgb(emSample) * max(uPbrEmissiveRgb.rgb, 0.0f);
                }
            }
            else if (uPbrEmissiveRgb.w > 0.5f)
            {
                // Authored RGB emissive factor without emissive texture (never multiplied by albedo).
                emissiveTexRgb = max(uPbrEmissiveRgb.rgb, 0.0f);
            }
        }
        else
#endif
        if (emissiveBoost > 0.0f && (matFlags & 4u) != 0u)
        {
            float3 emSample = firedodoSampleEmissiveWrap(emissiveUv, dEmissiveUvDx, dEmissiveUvDy).rgb;
            emissiveTexRgb = firedodoSrgbToLinearRgb(emSample) * emissiveBoost;
        }
        if ((matFlags & 1024u) != 0u && emissiveBoost > 0.0f)
        {
            hdrGlowMask = max(hdrGlowMask, firedodoPerceptualGlowMask(emissiveBoost * 0.85f));
        }
    }
    else if (emissiveBoost > 0.0f)
    {
        if ((matFlags & 4u) != 0u)
        {
            float3 emSample = firedodoSampleEmissiveWrap(detailUv, dDetailUvDx, dDetailUvDy).rgb;
            emissiveTexRgb = (useLinearMeshAlbedo ? firedodoSrgbToLinearRgb(emSample) : emSample) * emissiveBoost;
        }
        else if ((matFlags & 1024u) != 0u)
        {
            const float glowStr = emissiveBoost;
            const float glowHdrGain = hasGlowMaskOutput
                ? (glowStr * 0.45f)
                : min(glowStr * (2.15f + min(glowStr, 2.5f) * 0.75f), 6.0f);
            emissiveTexRgb = albedo * glowHdrGain;
            hdrGlowMask = max(hdrGlowMask, firedodoPerceptualGlowMask(glowStr * 0.95f));
        }
        else if ((matFlags & 0x00100000u) != 0u && emissiveBoost > 0.551f)
        {
            const float excessGlow = emissiveBoost - 0.55f;
            const float glowHdrGain = hasGlowMaskOutput
                ? (excessGlow * 0.45f)
                : min(excessGlow * (2.15f + min(excessGlow, 2.5f) * 0.75f), 6.0f);
            emissiveTexRgb = albedo * glowHdrGain;
            hdrGlowMask = max(hdrGlowMask, firedodoPerceptualGlowMask(excessGlow * 0.95f));
        }
        else if (!hasLiveA4Sky || emissiveBoost <= 0.5f)
        {
            emissiveTexRgb = albedo * emissiveBoost;
        }
    }
    else if (uMaterialParams.z < -1.001f && (matFlags & 1024u) != 0u)
    {
        legacyEmissiveMask = max(legacyEmissiveMask, saturate(texAlpha));
        const float glowStr = (-uMaterialParams.z - 1.0f) * saturate(texAlpha);
        const float glowHdrGain = hasGlowMaskOutput
            ? (glowStr * 0.45f)
            : min(glowStr * (2.15f + min(glowStr, 2.5f) * 0.75f), 6.0f);
        emissiveTexRgb = albedo * glowHdrGain;
        hdrGlowMask = max(hdrGlowMask, firedodoPerceptualGlowMask(glowStr * 0.95f));
    }
    else if (uMaterialParams.z < -1e-4f && (matFlags & 1024u) != 0u)
    {
        // Paket 3: SL Blinn-Phong DIFFUSE_ALPHA_MODE_EMISSIVE without Prim Glow uses mix(lit, albedo, mask), 0 additive boost.
        legacyEmissiveMask = max(legacyEmissiveMask, saturate(texAlpha) * min(-uMaterialParams.z, 1.0f));
    }
    const float emPeak = max(emissiveTexRgb.r, max(emissiveTexRgb.g, emissiveTexRgb.b));
    hdrGlowMask = max(hdrGlowMask, saturate((emPeak - 1.0f) * 0.35f));

    const bool useCoherentA4Pbr = (isGltfPbr && (uPbrSelectedLightAndClassicMode.w >= 0.0f)) || hasLiveA4Sky;
    const bool a4ClassicMode = useCoherentA4Pbr && (uPbrSelectedLightAndClassicMode.w > 0.5f);
    float3 L = useCoherentA4Pbr
        ? (dot(uPbrSelectedWorldLightAndLightnormY.xyz, uPbrSelectedWorldLightAndLightnormY.xyz) > 1e-12f
              ? normalize(uPbrSelectedWorldLightAndLightnormY.xyz)
              : uSunDirAndIntensity.xyz)
        : uSunDirAndIntensity.xyz;
    const bool litParticleActive = isParticle && ((uPunctualAndWaveBCounts.w & 4194304u) != 0u);
    if (litParticleActive)
    {
        N = firedodoPerturbParticleSphereNormal(baseUv, V, N);
        geomN = N;
        specAaFilteredN = N;
    }
    const bool isTwoSidedBlinnFoliage = !isGltfPbr && (resolvedAlphaCutoff > 0.001f) && ((matFlags & 128u) == 0u);
    const bool isPbrCutoutFoliage = isGltfPbr && !isTerrainMat && ((matFlags & 128u) == 0u) && (resolvedAlphaCutoff >= 0.02f || usesAuthoredPbrMask(matFlags));
    // Light behind a leaf shines through it. That goes for a see-through surface only where its texture is denser
    // than on average, as on the picture of a leaf. Glass, or a wall that fades, is equally dense all over.
    float leafLike = 1.0f;
#ifdef FIREDODO_SM66_BINDLESS
    if (isTwoSidedBlinnFoliage && ((matFlags & 16u) != 0u))
    {
        leafLike = smoothstep(0.05f, 0.25f, texAlpha - firedodoMeanAlbedoAlpha());
    }
#endif
)") + std::string(R"(
    // Match Stock SL alphaF.glsl & pbralphaF.glsl: firedodoOrientLitNormal already flips back-facing
    // triangle normals toward the camera (gl_FrontFacing ? 1 : -1), so rigged alpha-blend clothing,
    // makeup, and hair use true camera-oriented frontLitNdotL & N (no fake backlit absNdotL rim wrap).
    float absNdotL = abs(dot(N, L));
    float absGeomNdotL = abs(dot(geomN, L));
    float frontLitNdotL = saturate(dot(skinDiffN, L));
    float3 sunN = (dot(N, L) >= 0.0f) ? N : -N;
    float NdotL = isTwoSidedBlinnFoliage
        ? (((matFlags & 1u) != 0u)
            ? max(absNdotL * 0.85f, absGeomNdotL * 0.65f)
            : (lerp(0.55f, 1.0f, absGeomNdotL) * max(absGeomNdotL, 0.35f)))
        : frontLitNdotL;
    NdotL = lerp(frontLitNdotL, NdotL, leafLike);
    float specNdotL = isTwoSidedBlinnFoliage ? frontLitNdotL : NdotL;
    float NdotV = max(dot(N, V), 1e-4f);

    // Alpha-blend draws do not cast into the CSM depth map and must not add 8-11 cm of Cascade-0 NDC bias
    // (0.00025..0.00035 on 320m zSpan) that punches straight through avatar arms/torso/roof shadows.
    float extraReceiverBias = isTwoSidedBlinnFoliage
        ? 0.00028f
        : ((((matFlags & (128u | 16u)) == 0u) && (resolvedAlphaCutoff > 0.0f || usesAuthoredPbrMask(matFlags))) ? 0.00025f : 0.0f);
    const float rawGeomNdotL = dot(geomN, L);
    float shadowNdotL = (isTwoSidedBlinnFoliage || isPbrCutoutFoliage || litParticleActive)
        ? max(absGeomNdotL, 0.35f)
        : max((rawGeomNdotL > 0.0f) ? min(NdotL, rawGeomNdotL) : absGeomNdotL, 0.20f);
    const float smoothShadowSunFace = saturate(rawGeomNdotL * 4.0f);
    float twoSidedFoliageCardOff = (!isGltfPbr && (matFlags & 128u) == 0u && (((matFlags & 16u) != 0u) || resolvedAlphaCutoff > 0.001f))
        ? 1.0f
        : 0.0f;
    const float3 surfaceShadowOffsetWS = lerp(
        geomN * (0.025f * smoothShadowSunFace) + L * (0.015f + 0.012f * (1.0f - smoothShadowSunFace)),
        L * 0.020f,
        twoSidedFoliageCardOff);
    float3 baseShadowOffsetWS = surfaceShadowOffsetWS;
    // Hashed-alpha hair (16384u) and 2-pass opaque hair core ((256u|512u)==256u) write thin-GBuffer
    // depth/normals in prepass and cast in the DXR BLAS, so DXR already traces full-res sun shadows +
    // DOM hair transmittance into ssShadowMaskTex (slot 8230u). Do not discard it back to coarse CSM.
    const bool isPrepassMatchedRiggedCard = ((matFlags & 128u) != 0u) &&
        (((matFlags & 16384u) != 0u) || ((matFlags & (256u | 512u)) == 256u));
    const bool allowScreenShadow = (!isRiggedTwoSidedCard || isPrepassMatchedRiggedCard) && !litParticleActive;
    float shadowVis = 1.0f;
#ifdef FIREDODO_SM66_BINDLESS
    const bool isNonRiggedWorldOverlay = ((matFlags & 128u) == 0u) && !isRiggedTwoSidedCard;
    // Layered rigged hair cards (>10 mm off head/neck/back or back-facing) must not inherit the opaque
    // body's DXR screen-space shadow mask (which forces 0 on back-facing body normals and clips hair shadows),
    // while flush <3.5 mm sunlit facial makeup decals and 4-10 mm sunlit hair cards over the hair core do.
    float effSsShadowW = isNonRiggedWorldOverlay
        ? max(coplanarOpaqueW, shadowOverlayW)
        : (isRiggedTwoSidedCard ? (riggedDecalW * smoothShadowSunFace) : coplanarOpaqueW);
    if (isRiggedTwoSidedCard && hairClass == 1u)
    {
        effSsShadowW = max(effSsShadowW, coplanarOpaqueW * smoothShadowSunFace);
    }
    const bool useCoplanarSsShadow =
        !isTwoSidedBlinnFoliage && !isPbrCutoutFoliage && !litParticleActive &&
        (effSsShadowW > 1e-4f) &&
        ((uPunctualAndWaveBCounts.w & 8388608u) != 0u) &&
        ((uPassModeAndFlags & 262144u) == 0u) &&
        ((uPassModeAndFlags & 0xFFu) >= 4u);
    if (useCoplanarSsShadow)
    {
        Texture2D<float> ssShadowMaskTex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8230u];
        const float ssVis = saturate(ssShadowMaskTex.Load(int3(int2(input.positionCS.xy), 0)));
        if (effSsShadowW >= 0.999f)
        {
            shadowVis = ssVis;
        }
        else
        {
            const float csmVis = computeDirectionalShadowFactorCsm(
                input.worldCamRel, baseShadowOffsetWS, input.shadowPosCS, shadowNdotL, extraReceiverBias, input.positionCS.xy, false);
            shadowVis = lerp(csmVis, ssVis, effSsShadowW);
        }
    }
    else
#endif
    {
        shadowVis = computeDirectionalShadowFactorCsm(
            input.worldCamRel, baseShadowOffsetWS, input.shadowPosCS, shadowNdotL, extraReceiverBias, input.positionCS.xy, allowScreenShadow);
    }
    const float sunCloudVis = firedodoEvalCloudShadowFactor(input.worldCamRel, L);
    shadowVis *= sunCloudVis;

    float3 sssSunLin = float3(0.0f, 0.0f, 0.0f);
    float3 sssAmbLin = float3(0.0f, 0.0f, 0.0f);
    float3 skinEnvLin = float3(0.0f, 0.0f, 0.0f);
    float3 skinFuzzEnvLin = float3(0.0f, 0.0f, 0.0f);
    float3 skinDirectSpecLin = float3(0.0f, 0.0f, 0.0f);
    float3 hairEnvLin = float3(0.0f, 0.0f, 0.0f);
    float hairOverlaySpecOcc = 1.0f;
    float eyeGloss = 0.0f;
    float eyeGlossVar = 0.0f;
    float3 eyeEnvLin = float3(0.0f, 0.0f, 0.0f);
#if defined(FIREDODO_SM66_BINDLESS) && !defined(FIREDODO_ALPHA_NO_RIGGED)
    {
        const float3 eyeDndu = ddx(geomN);
        const float3 eyeDndv = ddy(geomN);
        const bool eyeEmissive = (emissiveBoost > 0.5f) ||
            (hdrGlowMask > 0.05f) ||
            (dot(max(emissiveTexRgb, 0.0f), float3(0.2126f, 0.7152f, 0.0722f)) > 0.15f);
        if (skinClass == 3u && uSkinDetailParams.w > 1e-3f &&
            !firedodoEyeHasExternalCornea(matFlags) &&
            ((matFlags & 16u) == 0u) && !furShellActive && !isParticle && !eyeEmissive &&
            (!isGltfPbr || metallic < 0.15f))
        {
            const float eyeAuthoredFade = isGltfPbr
                ? (smoothstep(0.14f, 0.26f, roughness) * saturate(1.0f - metallic * 4.0f))
                : ((1.0f - smoothstep(0.65f, 0.84f, legacyGloss)) * (1.0f - smoothstep(0.12f, 0.35f, legacyEnvIntensity)));
            eyeGloss = clamp(uSkinDetailParams.w, 0.0f, 2.0f) * eyeAuthoredFade;
            if (eyeGloss > 1e-3f)
            {
                const float eyeNormVar = dot(eyeDndu, eyeDndu) + dot(eyeDndv, eyeDndv);
                eyeGlossVar = min(max(eyeNormVar - 0.012f, 0.0f) * 0.12f, 0.05f);
            }
        }
    }
#endif
    float3 lit = float3(0.0f, 0.0f, 0.0f);
    float3 a4LinearHorizonFog = float3(0.0f, 0.0f, 0.0f);
#ifdef FIREDODO_SM66_BINDLESS
    FiredodoAirLight air = (FiredodoAirLight)0;
    air.lampShare = float3(1.0f, 1.0f, 1.0f);
    if (!isParticle || litParticleActive)
    {
        air = firedodoReadAirLight(input.worldCamRel, N);
    }
#endif
    if (useCoherentA4Pbr)
    {
        // Central stock A4 atmospheric lighting consumer (atmosphericsFuncs.glsl + deferredUtil.glsl + reflectionProbeF.glsl)
        float3 a4Sunlight = uPbrSelectedLightAndClassicMode.xyz;
        float3 a4Ambient = uPbrAmbientAndCloudShadow.xyz;
        float a4CloudShadow = saturate(uPbrAmbientAndCloudShadow.w);
        float3 a4BlueDensity = uPbrBlueDensityAndHazeDensity.xyz;
        float a4HazeDensity = uPbrBlueDensityAndHazeDensity.w;
        float a4SunScale = uPbrScalesAndDensity.x;
        float a4AmbScale = uPbrScalesAndDensity.y;
        float a4DensityMult = uPbrScalesAndDensity.z;
        float a4MaxY = max(uPbrScalesAndDensity.w, 1.0f);
        float a4LightnormY = uPbrSelectedWorldLightAndLightnormY.w;

        float3 lightAtten = (a4BlueDensity + a4HazeDensity * 0.25f) * (a4DensityMult * a4MaxY);
        float aboveHorizonFactor = 1.0f / max(1e-6f, a4LightnormY);
        float3 sunlit = a4Sunlight * exp(-lightAtten * aboveHorizonFactor);
        float3 tmpAmbient = a4Ambient + (1.0f - a4Ambient) * (a4CloudShadow * 0.5f);
        float3 amblit = pow(max(tmpAmbient, 0.0f), 0.9f) * 0.57f;
        float ambAngle = min(abs(dot(N, L)), 1.0f) * 0.5f;
        amblit *= (1.0f - ambAngle * ambAngle);
        if (!a4ClassicMode)
        {
            amblit = firedodoSrgbToLinearRgb(amblit);
            amblit = dot(amblit, float3(0.2126f, 0.7152f, 0.0722f)).xxx;
            sunlit = firedodoSrgbToLinearRgb(sunlit);
        }
        sunlit *= a4SunScale;
        amblit *= a4AmbScale;
        if (a4ClassicMode)
        {
            // softenLightF.glsl:806 & pbralphaF.glsl:165 classic_mode sun multiplier
            sunlit *= 1.35f;
        }
)") + std::string(R"(
        // Linear sky fallback IBL (derived strictly from linear atmospheric terms, never old encoded envReflection)
        float3 linAmbSky = a4ClassicMode ? (firedodoSrgbToLinearRgb(max(tmpAmbient, 0.0f)) * a4AmbScale) : amblit;
        float3 linSunSky = a4ClassicMode
            ? (firedodoSrgbToLinearRgb(max(a4Sunlight * exp(-lightAtten * aboveHorizonFactor), 0.0f)) * (a4SunScale * uWeatherDaylightShares.z))
            : sunlit;
        a4LinearHorizonFog = linAmbSky * 0.95f + linSunSky * 0.08f;
        const float3 iblReflN = (eyeGloss > 1e-3f)
            ? geomN
            : ((hairAnisoStrength > 1e-3f)
                ? firedodoComputeHairAnisoIblNormal(specAaFilteredN, hairTangent, V, saturate(hairAnisoStrength * 0.28f))
                : specAaFilteredN);
        float3 R_ibl = reflect(-V, iblReflN);
        float3 linearSkyZenith = max(linAmbSky * 1.15f + max(a4BlueDensity, 0.0f) * (0.35f * a4AmbScale), linAmbSky * 0.55f);
        float3 linearSkyHorizon = linAmbSky * 0.95f + linSunSky * (0.12f * saturate(1.0f - abs(R_ibl.z)));
        float3 linearSkyGround = linAmbSky * 0.25f;
        float3 iblRadiance = (R_ibl.z >= 0.0f)
            ? lerp(linearSkyHorizon, linearSkyZenith, smoothstep(0.0f, 0.85f, R_ibl.z))
            : lerp(linearSkyHorizon, linearSkyGround, saturate(-R_ibl.z * 2.5f));
        float3 legacyEnvRad = iblRadiance;
        if (specAaEnvFilter > 0.0f)
        {
            float3 iblPrefiltered = lerp(lerp(linearSkyGround, linearSkyZenith, 0.55f), linearSkyHorizon, 0.42f);
            iblRadiance = lerp(iblRadiance, iblPrefiltered, specAaEnvFilter * (isTwoSidedBlinnFoliage ? 0.28f : 0.82f));
        }
        const float hairBlinnRough = clamp(0.40f - legacyGloss * 0.16f, 0.24f, 0.40f);
        const float iblEffRough = (!isGltfPbr && hairAnisoStrength > 1e-3f) ? min(roughness, hairBlinnRough) : roughness;
        const float roughIblPrefilter = max(
            smoothstep(0.28f, 0.72f, iblEffRough) * 0.85f,
            (isTwoSidedBlinnFoliage || isPbrCutoutFoliage) ? 0.80f : 0.0f);
        iblRadiance = lerp(iblRadiance, linAmbSky * 0.65f, roughIblPrefilter);
        float rDotSun = saturate(dot(R_ibl, L));
        if (rDotSun > 0.0f && shadowVis > 1e-4f)
        {
            float sunGloss = saturate(1.0f - iblEffRough);
            float sunPow = lerp(4.0f, 128.0f, sunGloss);
            float preSunPow = lerp(4.0f, 128.0f, saturate(1.0f - preSpecAaRoughness));
            float sunNorm = (specAaEnvFilter > 0.0f) ? ((sunPow + 2.0f) / max(preSunPow + 2.0f, 6.0f)) : 1.0f;
            const float foliageSheenAtten = (isTwoSidedBlinnFoliage || isPbrCutoutFoliage) ? (1.0f - 0.65f * specAaEnvFilter) : 1.0f;
            iblRadiance += linSunSky * pow(rDotSun, sunPow) * sunNorm * (0.15f + 0.85f * sunGloss * sunGloss) * shadowVis * foliageSheenAtten;
            legacyEnvRad += linSunSky * pow(rDotSun, 96.0f) * shadowVis * foliageSheenAtten;
        }

        float probeAmbScale = max(0.0f, uReflectionProbeParams.w);
        float skyHdrScale = max(abs(uEepSunColorAndIntensity.w), 0.05f);
        // Match dxrTracePixelBody rigSkyN upward hemisphere tilt on rigged hair/alpha cards so back-facing
        // strands sample sky irradiance consistently with the opaque rigged avatar underneath.
        const float3 rigIrrN = isRiggedTwoSidedCard ? normalize(N + float3(0.0f, 0.0f, 0.45f)) : N;
        float3 irradiance = amblit;
        if (!a4ClassicMode && probeAmbScale > 0.0f && a4DensityMult > 0.0f && (a4SunScale + a4AmbScale) > 0.0f)
        {
            // Stock Second Life mDefaultProbe (Probe 0) sky bounce irradiance & distant sky radiance
            // (llsettingsvo.cpp:695-714,831-835 + skyV.glsl:108-165 + skyF.glsl:114 + irradianceGenF.glsl:195).
            float bdMin = min(a4BlueDensity.r, min(a4BlueDensity.g, a4BlueDensity.b));
            float bdMax = max(a4BlueDensity.r, max(a4BlueDensity.g, a4BlueDensity.b));
            float bdL = max(0.5f * (bdMin + bdMax), 0.0f);
            float bhL = clamp(bdL * 1.12f, 0.0f, 1.5f);
            float combL = max(bdL + abs(a4HazeDensity), 1e-5f);
            float bwL = bdL / combL;
            float hwL = abs(a4HazeDensity) / combL;
            float hhVal = 0.19f;

            float offAxisSky = 1.0f / max(1e-4f, 0.42f + max(0.0f, a4LightnormY));
            float3 sunSkySrgb = max(a4Sunlight, 0.0f) * exp(-lightAtten * offAxisSky);
            float sunSkyL = 0.5f * (min(sunSkySrgb.r, min(sunSkySrgb.g, sunSkySrgb.b)) +
                                    max(sunSkySrgb.r, max(sunSkySrgb.g, sunSkySrgb.b)));
            float3 ambBounce = max(a4Ambient, 0.0f) * 0.35f;
            float ambBounceL = 0.5f * (min(ambBounce.r, min(ambBounce.g, ambBounce.b)) +
                                       max(ambBounce.r, max(ambBounce.g, ambBounce.b)));

            float tauSky = combL * (a4DensityMult * a4MaxY / 0.42f);
            float transSky = exp(-clamp(tauSky, 0.0f, 12.0f));
            float hazeGlowAvg = (uEepSunColorAndIntensity.w > 0.05f) ? 0.72f : 0.0f;
            float aboveCloudSrgb = (bhL * bwL * (sunSkyL + ambBounceL) +
                                    hhVal * hwL * (sunSkyL * hazeGlowAvg + ambBounceL)) * (1.0f - transSky);
            float sunBelowL = sunSkyL * (1.0f - a4CloudShadow);
            float ambBelowL = ambBounceL + max(0.0f, 1.0f - ambBounceL) * (a4CloudShadow * 0.5f);
            float belowCloudSrgb = bhL * bwL * (sunBelowL + ambBelowL) +
                                   hhVal * hwL * (sunBelowL * hazeGlowAvg + ambBelowL);
            float skyDomeSrgb2x = clamp(lerp(aboveCloudSrgb, belowCloudSrgb, 1.0f - sqrt(sqrt(transSky))) * 2.0f, 0.0f, 5.0f);
            float skyDomeLinear = firedodoSrgbToLinearChannel(skyDomeSrgb2x) * skyHdrScale;

            float3 skyZenLin = firedodoSrgbToLinearRgb(clamp(uEepSkyZenithAndMoon.xyz, 0.0f, 5.0f)) * skyHdrScale;
            float3 skyHorLin = firedodoSrgbToLinearRgb(clamp(uEepSkyHorizonAndHaze.xyz, 0.0f, 5.0f)) * skyHdrScale;
            a4LinearHorizonFog = skyHorLin;
            float3 rawSkyAvg = lerp(skyHorLin, skyZenLin, 0.45f);
            float rawSkyLuma = dot(rawSkyAvg, float3(0.2126f, 0.7152f, 0.0722f));
            float3 skyTintLin = (rawSkyLuma > 1e-4f)
                ? lerp(skyDomeLinear.xxx, rawSkyAvg * (skyDomeLinear / rawSkyLuma), 0.45f)
                : skyDomeLinear.xxx;

            float3 groundBounceLin = sunlit * 0.16f + skyTintLin * 0.22f;
            float hemiUp = (isTwoSidedBlinnFoliage || isPbrCutoutFoliage)
                ? 0.62f
                : saturate(rigIrrN.z * 0.5f + 0.5f);
            float3 probe0Irr = lerp(groundBounceLin, skyTintLin, 0.35f + 0.65f * hemiUp);
            irradiance = lerp(amblit, probe0Irr * probeAmbScale, min(probeAmbScale, 1.0f));

            float3 skyRefl = (R_ibl.z >= 0.0f)
                ? lerp(skyHorLin, skyZenLin, pow(saturate(R_ibl.z), 0.55f))
                : lerp(skyHorLin, groundBounceLin, saturate(-R_ibl.z * 2.5f));
            float3 sharpSkyRefl = skyRefl;
            if (specAaEnvFilter > 0.0f)
            {
                float3 skyPrefiltered = lerp(lerp(groundBounceLin, skyZenLin, 0.55f), skyHorLin, 0.42f);
                skyRefl = lerp(skyRefl, skyPrefiltered, specAaEnvFilter * (isTwoSidedBlinnFoliage ? 0.28f : 0.82f));
            }
            const float roughSkyPrefilter = max(
                smoothstep(0.28f, 0.72f, iblEffRough) * 0.90f,
                (isTwoSidedBlinnFoliage || isPbrCutoutFoliage) ? 0.84f : 0.0f);
            skyRefl = lerp(skyRefl, probe0Irr, roughSkyPrefilter);
            if (rDotSun > 0.0f && shadowVis > 1e-4f)
            {
                float sunGloss = saturate(1.0f - iblEffRough);
                float sunPow = lerp(4.0f, 128.0f, sunGloss);
                float preSunPow = lerp(4.0f, 128.0f, saturate(1.0f - preSpecAaRoughness));
                float sunNorm = (specAaEnvFilter > 0.0f) ? ((sunPow + 2.0f) / max(preSunPow + 2.0f, 6.0f)) : 1.0f;
                const float foliageSheenAtten = (isTwoSidedBlinnFoliage || isPbrCutoutFoliage) ? (1.0f - 0.65f * specAaEnvFilter) : 1.0f;
                skyRefl += sunlit * pow(rDotSun, sunPow) * sunNorm * (0.15f + 0.85f * sunGloss * sunGloss) * shadowVis * foliageSheenAtten;
                sharpSkyRefl += sunlit * pow(rDotSun, 96.0f) * shadowVis * foliageSheenAtten;
            }
            iblRadiance = lerp(iblRadiance, skyRefl, min(probeAmbScale, 1.0f));
            legacyEnvRad = lerp(legacyEnvRad, sharpSkyRefl, min(probeAmbScale, 1.0f));
        }

)") + std::string(R"(
        // Under the closed clouds of the weather the light comes from the whole sky, but not into a room.
        float deck = 0.0f;
        float underRoof = 0.0f;
        float3 deckLight = float3(0.0f, 0.0f, 0.0f);
        if (uWeatherDaylight.w > 1e-3f)
        {
            // An avatar in a room can have a wall right behind it, so its back does not look as far out as a house does.
            const float2 skyAndRoof = firedodoEvalSkyAndRoof(
                input.worldCamRel + uCameraOriginAndTime.xyz, geomN * (isRiggedSurfLit ? 0.35f : 1.0f), isTwoSidedBlinnFoliage || isPbrCutoutFoliage);
            deck = uWeatherDaylight.w * skyAndRoof.x;
            underRoof = uWeatherDaylight.w * skyAndRoof.y;
            deckLight = firedodoOvercastLight((isTwoSidedBlinnFoliage || isPbrCutoutFoliage) ? 0.35f : rigIrrN.z);
            const float3 deckMirrored = firedodoOvercastSky(R_ibl);
            iblRadiance = lerp(iblRadiance, lerp(deckMirrored, deckLight, roughIblPrefilter), deck);
            legacyEnvRad = lerp(legacyEnvRad, deckMirrored, deck);
            a4LinearHorizonFog = lerp(a4LinearHorizonFog, uWeatherDaylight.rgb * 0.5f, uWeatherDaylight.w);
            // The region's own light. On old skies it is the only light in a room, so more of it stays when the camera is there too.
            // The picture in a mirror has its camera behind the mirror, and that place says nothing.
#ifdef FIREDODO_SM66_BINDLESS
            const bool inMirrorPicture = (uPassModeAndFlags & 262144u) != 0u;
#else
            const bool inMirrorPicture = false;
#endif
            const float roofed = inMirrorPicture ? 1.0f : firedodoLightUnderRoof(underRoof, uCameraOriginAndTime.xyz);
            irradiance *= a4ClassicMode ? pow(lerp(1.0f - 0.5f * underRoof, roofed, 0.5f), 1.0f / 2.2f) : roofed;
        }

#ifdef FIREDODO_SM66_BINDLESS
        const bool isInPlanarMirrorPassGtao = ((uPassModeAndFlags & 262144u) != 0u);
#else
        const bool isInPlanarMirrorPassGtao = false;
#endif
        const bool skipGtaoBentNormal = isRiggedTwoSidedCard || (!isGltfPbr && !isTerrainMat) || isRiggedSurfLit || isInPlanarMirrorPassGtao;
        const float probeRadRoughness = !isGltfPbr
            ? ((legacyGloss <= 1e-4f && legacyEnvIntensity > 1e-4f)
                ? 0.0f
                : ((eyeGloss > 1e-3f) ? 0.03f : ((hairAnisoStrength > 1e-3f) ? hairBlinnRough : ((skinGloss > 1e-3f) ? 0.55f : saturate(1.0f - legacyGloss)))))
            : ((eyeGloss > 1e-3f) ? min(roughness, 0.03f) : roughness);
        float capturedRadWeight = 0.0f;
#if defined(FIREDODO_PBR_CAPTURED_IBL) || defined(FIREDODO_SM66_BINDLESS)
#ifdef FIREDODO_SM66_BINDLESS
        const bool capturedIblActive = isBindlessCapturedIblActive();
        // Evaluate room reflection probes in planar mirrors too so indoor floors keep room lighting
        // instead of falling back to blue sky ambient.
        const bool isPlanarMirrorIblSkip = false;
        const uint activeMultiProbeCount = min(uPunctualAndWaveBCounts.z, 16u);
        const bool needProbeRadiance =
            isGltfPbr || (legacyEnvIntensity > 1e-4f) || (legacyGloss > 1e-4f) ||
            (skinEnvGlossWeight > 1e-3f) || (eyeGloss > 1e-3f) || (hairAnisoStrength > 1e-3f) || isExplicitMirrorFrag;
        float mpRadW = 0.0f;
        if (activeMultiProbeCount > 0u && !isPlanarMirrorIblSkip && (needProbeRadiance || !a4ClassicMode))
        {
            float gtaoBentConfMp = 0.0f;
            float3 irrDirN = skipGtaoBentNormal
                ? rigIrrN
                : firedodoSampleScreenGtaoBentNormal(input.positionCS.xy, N, gtaoBentConfMp);
            mpRadW = firedodoEvaluateBindlessMultiProbes(
                input.worldCamRel,
                R_ibl,
                irrDirN,
                probeRadRoughness,
                probeAmbScale,
                !a4ClassicMode,
                amblit,
                underRoof,
                iblRadiance,
                irradiance,
                needProbeRadiance);
            capturedRadWeight = max(capturedRadWeight, needProbeRadiance ? mpRadW : 0.0f);
            if (!isGltfPbr && needProbeRadiance && mpRadW > 1e-4f)
            {
                legacyEnvRad = lerp(legacyEnvRad, iblRadiance, mpRadW);
            }
        }
#else
        const bool capturedIblActive = true;
        const bool isPlanarMirrorIblSkip = false;
        const bool needProbeRadiance = true;
        const float mpRadW = 0.0f;
#endif
        {
            const float capturedProbeRadius = uReflectionProbePosRadius.w;
            if (!isPlanarMirrorIblSkip && mpRadW < 0.99f &&
                capturedIblActive && capturedProbeRadius > 0.0f && isfinite(capturedProbeRadius) &&
                ((needProbeRadiance && uReflectionProbeParams.z > 0.5f) || (!a4ClassicMode && uReflectionProbeParams.y > 0.5f)))
            {
                float3 probeOffset = (input.worldCamRel - uReflectionProbePosRadius.xyz) / capturedProbeRadius;
                float probeOffsetSq = dot(probeOffset, probeOffset);
                if (probeOffsetSq < 1.0f)
                {
                    float probeWeight = (1.0f - smoothstep(0.64f, 1.0f, probeOffsetSq)) * (1.0f - mpRadW);
                    const bool primaryIsAutoProbe = (uReflectionProbeParams.z > 1.5f);
                    float reflLenSq = dot(R_ibl, R_ibl);
                    if (needProbeRadiance && uReflectionProbeParams.z > 0.5f && reflLenSq > 1e-8f && isfinite(reflLenSq))
                    {
                        float3 ray = R_ibl * rsqrt(reflLenSq);
                        float3 probeDir = ray;
                        if (!primaryIsAutoProbe)
                        {
                            float projected = dot(probeOffset, ray);
                            float sphereExit = sqrt(max(0.0f, projected * projected + 1.0f - probeOffsetSq)) - projected;
                            probeDir = probeOffset + sphereExit * ray;
                        }
                        float probeLod = probeRadRoughness * max(0.0f, uReflectionProbeParams.x);
                        float3 capturedRad = max(0.0f, firedodoSampleReflProbeCubeLevel(probeDir, probeLod).rgb);
                        iblRadiance = lerp(iblRadiance, capturedRad, probeWeight);
                        if (!isGltfPbr && legacyEnvIntensity > 1e-4f)
                        {
                            float3 sharpCapRad = (probeLod > 0.05f)
                                ? max(0.0f, firedodoSampleReflProbeCubeLevel(probeDir, 0.0f).rgb)
                                : capturedRad;
                            legacyEnvRad = lerp(legacyEnvRad, sharpCapRad, probeWeight);
                        }
                        capturedRadWeight = max(capturedRadWeight, probeWeight);
                    }
                    if (!a4ClassicMode && uReflectionProbeParams.y > 0.5f)
                    {
                        float gtaoBentConfProbe = 0.0f;
                        float3 irrN = skipGtaoBentNormal
                            ? rigIrrN
                            : firedodoSampleScreenGtaoBentNormal(input.positionCS.xy, N, gtaoBentConfProbe);
                        float3 probeNormDir = irrN;
                        if (!primaryIsAutoProbe)
                        {
                            float projN = dot(probeOffset, irrN);
                            float exitN = sqrt(max(0.0f, projN * projN + 1.0f - probeOffsetSq)) - projN;
                            probeNormDir = probeOffset + exitN * irrN;
                        }
                        float3 capturedIrr = max(0.0f, firedodoSampleIrrProbeCubeLevel(probeNormDir, 0.0f).rgb) * probeAmbScale;
                        float3 targetIrr = lerp(amblit, capturedIrr, min(probeAmbScale, 1.0f));
                        const float3 takenAt = uReflectionProbePosRadius.xyz + uCameraOriginAndTime.xyz;
                        irradiance = lerp(irradiance, targetIrr * firedodoLightUnderRoof(underRoof, takenAt), probeWeight);
                    }
                }
            }
        }
        float mirrorBlend = 0.0f;
#if defined(FIREDODO_SM66_BINDLESS) && !defined(FIREDODO_ALPHA_NO_MIRROR)
        float3 mirrorLinRgb = float3(0.0f, 0.0f, 0.0f);
        if (firedodoSamplePlanarHeroMirror(input.worldCamRel, geomN, N, planarSampleRoughness, matFlags, isTerrainMat, mirrorLinRgb, mirrorBlend))
        {
            const float radianceWeight = legacyPlanarEnvWeight > 0.0f ? mirrorBlend * legacyPlanarEnvWeight : mirrorBlend;
            iblRadiance = lerp(iblRadiance, mirrorLinRgb, radianceWeight);
            legacyEnvRad = lerp(legacyEnvRad, mirrorLinRgb, radianceWeight);
        }
#endif
#endif
        if (deck > 0.0f)
        {
            // After the probes: what they have caught of the sky is the same light once more. Old skies want it as sRGB.
            irradiance = lerp(irradiance,
                a4ClassicMode ? (firedodoLinearToSrgbRgb(deckLight * (1.0f / 1.1f)) * (1.0f / 0.9f)) : deckLight, deck);
        }
#ifdef FIREDODO_SM66_BINDLESS
        if (air.trust > 0.0f)
        {
            // The traced light goes in as a factor on this, so it must not be zero.
            irradiance = max(irradiance, 1e-4f);
        }
#endif
        sssSunLin = a4ClassicMode ? (linSunSky * 1.35f) : max(sunlit, 0.0f);
        sssAmbLin = a4ClassicMode ? (firedodoSrgbToLinearRgb(max(irradiance * 0.9f, 0.0f)) * aoFactor) : max(irradiance * aoFactor, 0.0f);
#ifdef FIREDODO_SM66_BINDLESS
        sssAmbLin = lerp(sssAmbLin, firedodoAirLightInPlaceOf(air, sssAmbLin, false), air.trust);
#endif
        if (skinEnvGlossWeight > 1e-3f)
        {
            skinEnvLin = max(iblRadiance, 0.0f) *
                (skinEnvGlossWeight * firedodoSkinEnvGloss(NdotV) * matAoFactor *
                 computeSpecularAO(NdotV, gtaoAo, 0.55f, uPunctualAndWaveBCounts.w) *
                 lerp(0.22f, 1.0f, shadowVis));
        }
        if (eyeGloss > 1e-3f)
        {
            const float eyeNdotV = max(dot(geomN, V), 0.02f);
            const float3 eyeIblSrc = (capturedRadWeight > 0.01f)
                ? lerp(max(legacyEnvRad, 0.0f), max(iblRadiance, 0.0f), capturedRadWeight)
                : max(legacyEnvRad, 0.0f);
            // Keep broad sky IBL subtle in shadow so dark brown irises never acquire a milky haze
            // while preserving crisp watery gloss and pinpoint direct sun/lamp catchlights.
            eyeEnvLin = eyeIblSrc *
                (eyeGloss * firedodoEyeEnvGloss(eyeNdotV) * 0.85f * matAoFactor *
                 computeSpecularAO(eyeNdotV, gtaoAo, 0.08f, uPunctualAndWaveBCounts.w) *
                 lerp(0.28f, 1.0f, shadowVis));
        }
        if (hairAnisoStrength > 1e-3f)
        {
            const float3 rawHairIblAlb = useLinearMeshAlbedo ? albedo : firedodoSrgbToLinearRgb(max(albedo, 0.0f));
            const float3 hairIblAlb = hasHairFilteredAlb ? lerp(rawHairIblAlb, hairFilteredLinAlb, 0.85f) : rawHairIblAlb;
            const float hairIblRough = isGltfPbr ? roughness : hairBlinnRough;
            // Keep anisotropic hair IBL subtle on both PBR and Blinn hair (with strand-ridge crevice modulation)
            // so dark/black hair retains rich velvety strand depth instead of washing out to chalky grey.
            const float hairEnvPbrScale = isGltfPbr ? 0.28f : 0.36f;
            hairEnvLin = firedodoEvalHairAnisoIbl(
                hairSmoothN, V, hairIblAlb, hairIblRough, hairAnisoStrength * hairEnvPbrScale * hairStrandRidge,
                iblRadiance * lerp(0.42f, 1.0f, shadowVis), sssAmbLin, matAoFactor * gtaoAo);
        }
)") + std::string(R"(
        if (isGltfPbr)
        {
            float nv = clamp(abs(dot(N, V)), 0.001f, 1.0f);
            float so = saturate(pow(nv + matAoFactor, 2.0f) - 1.0f + matAoFactor);
            iblRadiance *= lerp(so, 1.0f, clamp((1.0f - roughness) * 0.75f, 0.0f, 0.85f));
            float gtaoSpecOcc = computeSpecularAO(nv, gtaoAo, roughness, uPunctualAndWaveBCounts.w);
            gtaoSpecOcc = lerp(gtaoSpecOcc, 1.0f, clamp((1.0f - roughness) * 0.85f + (1.0f - nv) * 0.55f, 0.0f, 0.95f));
            if (!skipGtaoBentNormal)
            {
                float gtaoBentConfSpec = 0.0f;
                const float3 gtaoBentSpecN = firedodoSampleScreenGtaoBentNormal(input.positionCS.xy, N, gtaoBentConfSpec);
                if (gtaoBentConfSpec > 0.01f)
                {
                    const float bentSpecVis = smoothstep(-0.18f, 0.32f, dot(R_ibl, gtaoBentSpecN));
                    gtaoSpecOcc *= lerp(1.0f, bentSpecVis, gtaoBentConfSpec * smoothstep(0.15f, 0.55f, roughness) * 0.65f);
                }
            }

            float dielectricF0 = isSmoothHorizontalPond ? 0.18f : 0.04f;
            float3 dc = albedo * (1.0f - dielectricF0) * (1.0f - metallic);
            float3 sc = lerp(float3(dielectricF0, dielectricF0, dielectricF0), albedo, metallic);
            bool notMirrorSurface = true;
#ifdef FIREDODO_SM66_BINDLESS
            const float explicitMirrorMask = (isExplicitMirrorFrag && roughness <= 0.22f)
                ? (1.0f - smoothstep(0.06f, 0.22f, roughness))
                : 0.0f;
            const float mirrorSurfaceFactor = saturate(max(mirrorBlend, explicitMirrorMask));
            const float maxLinAlbedo = max(albedo.r, max(albedo.g, albedo.b));
            // Match Stock SL pbralphaF.glsl + reflectionProbeF.glsl: authored translucent metallic glass
            // (e.g. Alpha=0.39, Metallic=0.80, Roughness=0.00) and textured metallic PBR mirrors keep
            // exact authored outAlpha and albedo-tinted sc; only legacy .dae low-alpha black-glass ORM
            // mirror sheets and opaque dark dielectric glass mirrors use mirrorFloor / opaque alpha boost.
            const bool isLegacyDaeAlphaMirror = !isTerrainMat &&
                (outAlpha < 0.98f) && (outAlpha <= 0.26f) && (maxLinAlbedo <= 0.05f) &&
                ((matFlags & 2u) != 0u) && (uMaterialParams.y < 0.05f) && (metallic >= 0.50f);
            const bool isDarkDielectricMirror = !isTerrainMat &&
                (outAlpha >= 0.98f) && (metallic < 0.25f) && (maxLinAlbedo <= 0.05f) && (roughness <= 0.12f);
            const bool isMetallicPbrMirror = !isTerrainMat &&
                (outAlpha >= 0.98f) && (metallic >= 0.65f) && (roughness <= 0.22f);
            const bool isSilveredOrGlassMirror = isLegacyDaeAlphaMirror || isDarkDielectricMirror || isMetallicPbrMirror;
            notMirrorSurface = !(mirrorSurfaceFactor > 1e-4f && isSilveredOrGlassMirror);
            if (mirrorSurfaceFactor > 0.0f && isSilveredOrGlassMirror)
            {
                gtaoSpecOcc = lerp(gtaoSpecOcc, 1.0f, mirrorSurfaceFactor);
                aoFactor = lerp(aoFactor, matAoFactor, mirrorSurfaceFactor);
                if (isLegacyDaeAlphaMirror || isDarkDielectricMirror)
                {
                    const float mirrorSmooth = 1.0f - smoothstep(0.04f, 0.22f, roughness);
                    const float mirrorReflAmt = saturate(mirrorSurfaceFactor * mirrorSmooth * 0.94f);
                    const float3 mirrorFloor = (isLegacyDaeAlphaMirror
                        ? lerp(float3(0.90f, 0.90f, 0.92f), float3(0.88f, 0.88f, 0.90f), metallic)
                        : float3(0.62f, 0.62f, 0.64f)) * mirrorReflAmt;
                    sc = lerp(sc, max(sc, mirrorFloor), mirrorSurfaceFactor * mirrorSmooth);
                    dc *= (1.0f - 0.96f * mirrorReflAmt);
                    if (isLegacyDaeAlphaMirror && mirrorSurfaceFactor > 0.05f)
                    {
                        dc *= outAlpha;
                        const float targetMirAlpha = lerp(mirrorReflAmt * 0.75f, 0.985f, saturate(mirrorBlend * mirrorSmooth));
                        outAlpha = max(outAlpha, targetMirAlpha);
                    }
                }
            }
#endif
            if (isSmoothHorizontalPond)
            {
                float pondReflectFactor = smoothstep(0.78f, 0.94f, smoothness);
                dc *= lerp(1.0f, 0.35f, pondReflectFactor);
            }

            float2 brdfSplit;
#if defined(FIREDODO_PBR_CAPTURED_IBL) || defined(FIREDODO_SM66_BINDLESS)
            if (capturedIblActive)
            {
                brdfSplit = firedodoSampleBrdfLutLevel(float2(nv, 1.0f - roughness));
            }
            else
#endif
            {
                float oneMinusNv = 1.0f - nv;
                brdfSplit = float2(1.0f - roughness * 0.25f, pow(oneMinusNv, 5.0f) * (1.0f - roughness));
            }
            const bool isPbrFoliageCard = isPbrCutoutFoliage && (metallic < 0.25f) && notMirrorSurface;
            float3 iblSpec = iblRadiance * (sc * brdfSplit.x + brdfSplit.y) * (matAoFactor * gtaoSpecOcc);
            if (isPbrFoliageCard)
            {
                iblSpec *= 0.35f;
            }

            float nlPunctual = 0.001f;
            float3 diffPunctual = float3(0.0f, 0.0f, 0.0f);
            float3 specPunctual = float3(0.0f, 0.0f, 0.0f);
            float3 pbrPunctualN = isPbrFoliageCard ? sunN : specAaFilteredN;
            firedodoPbrPunctual(dc, sc, roughness, pbrPunctualN, V, L, nlPunctual, diffPunctual, specPunctual);
            if (skinDiffuseSoftness > 1e-3f)
            {
                const float skinDiffNl = saturate(dot(skinDiffN, L));
                diffPunctual *= clamp(skinDiffNl / max(nlPunctual, 0.05f), 0.55f, 1.45f);
            }
            if (isPbrFoliageCard && dot(N, L) <= 0.0f)
            {
                nlPunctual = lerp(0.22f, 0.55f, absNdotL);
                specPunctual *= 0.10f;
            }

            float3 overlayIndirectOcc = float3(1.0f, 1.0f, 1.0f);
            float overlayReflectionOcc = 1.0f;
#if defined(FIREDODO_SM66_BINDLESS) && !defined(FIREDODO_OPAQUE_MASK_PASS_ONLY)
            if (((uPassModeAndFlags & 0xFFu) >= 4u) &&
                (uDxrPhase2Params.x > 1.5f))
            {
                const float3 linSunForOcc = a4ClassicMode ? (linSunSky * 1.35f) : max(sunlit, 0.0f);
                const bool isMatteWorldOverlay =
                    (outAlpha > 0.03f) && (roughness >= 0.25f) && (metallic < 0.5f) && (hdrGlowMask < 0.05f);
                overlayIndirectOcc = firedodoComputeAlphaPtIndirectOcc(
                    linSunForOcc,
                    L,
                    N,
                    shadowVis,
                    effSsShadowW,
                    outAlpha,
                    isRiggedTwoSidedCard && !isParticle,
                    isMatteWorldOverlay,
                    ((matFlags & 16u) != 0u) && isNonRiggedWorldOverlay && !isParticle,
                    !a4ClassicMode && (probeAmbScale > 0.001f),
                    hdrGlowMask);
                overlayReflectionOcc = overlayIndirectOcc.x;
            }
            if (air.trust > 0.0f)
            {
                // The whole picture gets 10 % more in classic mode, and the traced light is not part of that.
                const float3 rasterAmb = max(a4ClassicMode
                    ? (firedodoSrgbToLinearRgb(irradiance * 0.9f) * (aoFactor * 1.1f))
                    : (irradiance * aoFactor), 1e-7f);
                const float3 airAmb = firedodoAirLightInPlaceOf(air, rasterAmb, (matFlags & 128u) != 0u);
                overlayIndirectOcc = lerp(overlayIndirectOcc, airAmb / rasterAmb, air.trust);
                overlayReflectionOcc = lerp(
                    overlayReflectionOcc,
                    lerp(firedodoAirReflectionShare(airAmb, rasterAmb), 1.0f, mirrorBlend),
                    air.trust);
            }
#endif
            float3 pbrColor = irradiance * dc * aoFactor * overlayIndirectOcc;
            iblSpec *= overlayReflectionOcc;
            hairOverlaySpecOcc = overlayReflectionOcc;
            if (a4ClassicMode)
            {
                // deferredUtil.glsl:608-615 classic_mode > 0
                float3 finalAmbient = firedodoSrgbToLinearRgb(irradiance * 0.9f) * dc * aoFactor * overlayIndirectOcc;
                float3 sunTerm = firedodoSrgbToLinearRgb(
                    firedodoLinearToSrgbRgb(min(pow(nlPunctual, 1.2f), shadowVis).xxx) * sunlit * 0.7f) * 3.141592653589793f;
                float3 finalSun = clamp(sunTerm * ((diffPunctual + specPunctual) * shadowVis), 0.0f, 10.0f);
                const float3 finalSunSrgb = firedodoLinearToSrgbRgb(finalSun) * 1.1f;
                pbrColor = firedodoSrgbToLinearRgb(
                    firedodoLinearToSrgbRgb(finalAmbient) + finalSunSrgb);
                // Keep splitDiffAmb at pure linear ambient (matches pbrColor exactly in shadow, avoids
                // nonlinear sRGB sun*ambient cross-term inflation that clips colored PT GI in sunlight).
                splitDiffAmb = max(finalAmbient, 0.0f);
            }
            else
            {
                splitDiffAmb = max(pbrColor, 0.0f);
                pbrColor += clamp(nlPunctual * (diffPunctual + specPunctual), 0.0f, 10.0f) * sunlit * 3.0f * shadowVis;
            }
            splitSpecIbl = max(iblSpec, 0.0f);
            lit = max(0.0f, pbrColor + iblSpec + emissiveTexRgb);
        }
)"
R"(        else
        {
            // Coherent linear HDR Blinn-Phong / Legacy surface lighting matching softenLightF.glsl:901-999
            float3 bpSpecTint = firedodoSrgbToLinearRgb(max(specTint, 0.0f));
            if (weatherWetAmt > 0.01f)
            {
                const float rainSpecFloor = saturate(weatherWetAmt * (weatherIsRiggedAvatar ? 0.88f : 0.45f));
                bpSpecTint = max(bpSpecTint, float3(rainSpecFloor, rainSpecFloor, rainSpecFloor));
            }
            const float shinyMirrorHint = (!isTwoSidedBlinnFoliage && legacyEnvIntensity >= 0.25f && (legacyGloss >= 0.65f || legacyEnvIntensity >= 0.70f))
                ? max(smoothstep(0.65f, 0.88f, legacyGloss), smoothstep(0.60f, 0.75f, legacyEnvIntensity))
                : 0.0f;
            float envMask = saturate(legacyEnvIntensity);
            if (isTwoSidedBlinnFoliage)
            {
                envMask *= lerp(1.0f, 0.25f, saturate(specAaEnvFilter + saturate(1.0f - NdotV) * 0.5f));
            }
            float bpEnvGain = lerp(0.65f, 0.92f, shinyMirrorHint);
            float bpMirrorBoost = 0.0f;
#if defined(FIREDODO_PBR_CAPTURED_IBL) || defined(FIREDODO_SM66_BINDLESS)
#if !defined(FIREDODO_SPEC_KIND) || (FIREDODO_SPEC_KIND != 1)
#ifdef FIREDODO_SM66_BINDLESS
            const float explicitBpMirror = (isExplicitMirrorFrag && (legacyGloss > 0.25f || legacyEnvIntensity >= 0.70f))
                ? max(smoothstep(0.25f, 0.70f, legacyGloss), smoothstep(0.60f, 0.75f, legacyEnvIntensity))
                : 0.0f;
            const float bpMirrorFactor = saturate(max(mirrorBlend, explicitBpMirror));
            const float glossyMirrorBoost = bpMirrorFactor * max(smoothstep(0.25f, 0.65f, legacyGloss), smoothstep(0.60f, 0.75f, legacyEnvIntensity));
            bpMirrorBoost = max(glossyMirrorBoost, mirrorBlend * legacyPlanarEnvWeight);
            if (bpMirrorBoost > 0.0f)
            {
                envMask = lerp(envMask, max(envMask, 0.92f), bpMirrorBoost);
                bpEnvGain = lerp(bpEnvGain, 0.95f, bpMirrorBoost);
                bpSpecTint = lerp(bpSpecTint, max(bpSpecTint, float3(0.90f, 0.90f, 0.92f)), bpMirrorBoost);
            }
#endif
#endif
#endif
            const bool useTerrainDielectricIbl = isTerrainMat && hasTerrainSplat4 && (legacyEnvIntensity <= 1e-4f) && (emissiveBoost <= 1e-4f);
            float3 kD_bp = ((useTerrainDielectricIbl ? 0.96f : 1.0f) * (1.0f - 0.96f * bpMirrorBoost)).xxx;
            if (!isTerrainMat && bpMirrorBoost > 0.05f && outAlpha < 0.98f)
            {
                kD_bp *= outAlpha;
                float targetBpMirAlpha = bpMirrorBoost * 0.75f;
#if !defined(FIREDODO_SPEC_KIND) || (FIREDODO_SPEC_KIND != 1)
#ifdef FIREDODO_SM66_BINDLESS
                targetBpMirAlpha = lerp(targetBpMirAlpha, 0.985f, saturate(mirrorBlend * max(smoothstep(0.25f, 0.75f, legacyGloss), smoothstep(0.60f, 0.75f, legacyEnvIntensity))));
#endif
#endif
                outAlpha = max(outAlpha, saturate(targetBpMirAlpha));
            }
            const float bpEffGtao = lerp(gtaoAo, 1.0f, bpMirrorBoost);
            const float bpEffAoFactor = lerp(aoFactor, matAoFactor, bpMirrorBoost);
            float3 overlayIndirectOccBp = float3(1.0f, 1.0f, 1.0f);
            float overlayReflectionOccBp = 1.0f;
#if defined(FIREDODO_SM66_BINDLESS) && !defined(FIREDODO_OPAQUE_MASK_PASS_ONLY)
            if (((uPassModeAndFlags & 0xFFu) >= 4u) &&
                (uDxrPhase2Params.x > 1.5f))
            {
                const float3 linSunForOccBp = a4ClassicMode ? (linSunSky * 1.35f) : max(sunlit, 0.0f);
                const bool isMatteWorldOverlayBp =
                    (outAlpha > 0.03f) && (legacyEnvIntensity < 0.35f) && (hdrGlowMask < 0.05f);
                overlayIndirectOccBp = firedodoComputeAlphaPtIndirectOcc(
                    linSunForOccBp,
                    L,
                    N,
                    shadowVis,
                    effSsShadowW,
                    outAlpha,
                    isRiggedTwoSidedCard && !isParticle,
                    isMatteWorldOverlayBp,
                    ((matFlags & 16u) != 0u) && isNonRiggedWorldOverlay && !isParticle,
                    !a4ClassicMode && (probeAmbScale > 0.001f),
                    hdrGlowMask);
                overlayReflectionOccBp = overlayIndirectOccBp.x;
            }
            if (air.trust > 0.0f)
            {
                const float3 rasterAmbBp = max(a4ClassicMode
                    ? (firedodoSrgbToLinearRgb(irradiance * (0.9f * bpEffGtao)) * (matAoFactor * 1.1f))
                    : (irradiance * bpEffAoFactor), 1e-7f);
                const float3 airAmbBp = firedodoAirLightInPlaceOf(air, rasterAmbBp, (matFlags & 128u) != 0u);
                overlayIndirectOccBp = lerp(overlayIndirectOccBp, airAmbBp / rasterAmbBp, air.trust);
                overlayReflectionOccBp = lerp(
                    overlayReflectionOccBp,
                    lerp(firedodoAirReflectionShare(airAmbBp, rasterAmbBp), 1.0f, bpMirrorBoost),
                    air.trust);
            }
#endif
            float3 bpDiffuse;
            hairOverlaySpecOcc = overlayReflectionOccBp;
            if (a4ClassicMode)
            {
                // I8 + linear indirect occlusion: apply overlayIndirectOccBp strictly in linear space
                // (never inside firedodoSrgbToLinearRgb, which would crush 0.28 -> 0.28^2.4 = 0.047),
                // matching PBR classic mode and keeping splitDiffAmb exact in linear HDR.
                float daCls = pow(NdotL, 1.2f);
                float3 sunContribCls = min(daCls, shadowVis).xxx;
                const float3 bpSunTerm = firedodoLinearToSrgbRgb(sunContribCls) * sunlit * 0.7f;
                const float3 bpScale = albedo * kD_bp * matAoFactor;
                const float3 bpAmbLin = firedodoSrgbToLinearRgb(irradiance * (0.9f * bpEffGtao)) * overlayIndirectOccBp;
                bpDiffuse = firedodoSrgbToLinearRgb(firedodoLinearToSrgbRgb(bpAmbLin) + bpSunTerm) * bpScale;
                splitDiffAmb = max(bpAmbLin * bpScale, 0.0f);
            }
            else
            {
                splitDiffAmb = max(albedo * kD_bp * irradiance * bpEffAoFactor * overlayIndirectOccBp, 0.0f);
                bpDiffuse = albedo * kD_bp * (irradiance * bpEffAoFactor * overlayIndirectOccBp + sunlit * (NdotL * shadowVis));
            }
            float3 sunSpecCol = a4ClassicMode ? firedodoSrgbToLinearRgb(max(sunlit, 0.0f)) : sunlit;
            float3 bpSpecN = specAaFilteredN;
            float3 bpSpec = firedodoEvalLegacyBlinnSpec(bpSpecN, V, L, legacyGloss, shadowVis, sunSpecCol, bpSpecTint);
            if (eyeGloss > 1e-3f)
            {
                bpSpec *= (1.0f - saturate(eyeGloss) * 0.80f);
            }
            if (useTerrainDielectricIbl)
            {
                float nvT = clamp(abs(dot(N, V)), 0.001f, 1.0f);
                float soT = saturate(pow(nvT + matAoFactor, 2.0f) - 1.0f + matAoFactor);
                float3 terrIblRad = iblRadiance * lerp(soT, 1.0f, clamp((1.0f - roughness) * 0.75f, 0.0f, 0.85f));
                float gtaoSpecOccT = computeSpecularAO(nvT, bpEffGtao, roughness, uPunctualAndWaveBCounts.w);
                float2 brdfSplitT;
#if defined(FIREDODO_PBR_CAPTURED_IBL) || defined(FIREDODO_SM66_BINDLESS)
                if (capturedIblActive)
                {
                    brdfSplitT = firedodoSampleBrdfLutLevel(float2(nvT, 1.0f - roughness));
                }
                else
#endif
                {
                    float oneMinusNvT = 1.0f - nvT;
                    brdfSplitT = float2(1.0f - roughness * 0.25f, pow(oneMinusNvT, 5.0f) * (1.0f - roughness));
                }
                float3 iblSpecT = terrIblRad * (0.04f * brdfSplitT.x + brdfSplitT.y) * (matAoFactor * gtaoSpecOccT);
                lit = max(0.0f, bpDiffuse + bpSpec + iblSpecT + emissiveTexRgb);
                splitSpecIbl = max(iblSpecT, 0.0f);
            }
            else
            {
                float envShadowAtten = lerp(lerp(0.85f, 1.0f, shadowVis), 1.0f, max(max(bpMirrorBoost, capturedRadWeight), saturate(legacyGloss)));
                const float rawBpSpecAo = computeSpecularAO(NdotV, bpEffGtao, roughness, uPunctualAndWaveBCounts.w);
                const float bpSpecAo = matAoFactor * lerp(rawBpSpecAo, 1.0f, saturate(legacyGloss * 0.75f + (1.0f - NdotV) * 0.75f));
                const float rainInMask = envFromRain * saturate(envMask / max(legacyEnvIntensity, 1e-4f));
                lit = bpDiffuse;
                const bool allowBpGlare = ((matFlags & 16u) != 0u) && (((matFlags & 256u) == 0u) || ((matFlags & 512u) != 0u));
                firedodoApplyLegacyGlossAndEnv(
                    lit, albedo, bpSpec, iblRadiance * overlayReflectionOccBp, legacyEnvRad * overlayReflectionOccBp, bpSpecTint, legacyGloss, envMask, rainInMask,
                    legacyEmissiveMask, NdotV, bpSpecAo, bpMirrorBoost, bpEnvGain, envShadowAtten,
                    emissiveTexRgb, allowBpGlare, input.color.a, outAlpha);
                splitSpecIbl = max(lit - bpDiffuse - bpSpec - emissiveTexRgb, 0.0f);
            }
            if (emissiveBoost > 0.5f && (matFlags & 1024u) == 0u && (matFlags & 4u) == 0u && (matFlags & 0x00100000u) == 0u)
            {
                lit = max(lit, albedo * (a4ClassicMode ? 1.0f : 1.25f));
                splitDiffAmb = float3(0.0f, 0.0f, 0.0f);
                splitSpecIbl = float3(0.0f, 0.0f, 0.0f);
            }
        }
    }
)"
R"(    else
    {
        float specAo = computeSpecularAO(NdotV, aoFactor, roughness, uPunctualAndWaveBCounts.w, matAoFactor);
        float dielectricF0 = isSmoothHorizontalPond ? 0.18f : 0.04f;
        float3 metalF0 = (isGltfPbr && !isTerrainMat && !isSmoothHorizontalPond)
            ? albedo
            : max(albedo, float3(0.04f, 0.04f, 0.04f));
        float3 F0 = isPbrMat
            ? lerp(float3(dielectricF0, dielectricF0, dielectricF0), metalF0, metallic)
            : (specTint * (0.04f + 0.22f * legacyGloss));
        float3 maxRoughF = max(float3(smoothness, smoothness, smoothness), F0);
        float oneMinusNdotV = saturate(1.0f - NdotV);
        float oneMinusNdotV2 = oneMinusNdotV * oneMinusNdotV;
        float fresnelGrazing = isSmoothHorizontalPond ? oneMinusNdotV2 : (oneMinusNdotV2 * oneMinusNdotV2 * oneMinusNdotV);
        float3 F = isPbrMat
            ? (F0 + (maxRoughF - F0) * fresnelGrazing)
            : (F0 * (0.35f + 0.65f * fresnelGrazing));
        float3 spec = float3(0.0f, 0.0f, 0.0f);
        if (specNdotL > 0.0f)
        {
            float3 H = normalize(L + V);
            float3 specN = specAaFilteredN;
            float NdotH = saturate(dot(specN, H));
            if (NdotH > 1e-4f)
            {
                float specPower = isPbrMat ? exp2(9.5f * smoothness + 1.0f) : exp2(7.5f * legacyGloss + 1.0f);
                spec = F * ((specPower + 2.0f) * (isPbrMat ? 0.085f : (0.045f * legacyGloss))) * pow(NdotH, specPower) * specNdotL;
                if (isSmoothHorizontalPond)
                {
                    float pondGlint = pow(NdotH, 280.0f) * 2.25f * smoothness;
                    spec += float3(pondGlint, pondGlint, pondGlint) * specNdotL;
                }
            }
        }

        float probeShadowMod = lerp(0.45f, 1.0f, shadowVis);
        float envSmoothMask = isPbrMat
            ? saturate(smoothness * smoothness * 0.85f + metallic * 0.55f + (isSmoothHorizontalPond ? 0.35f : 0.0f))
            : saturate(legacyEnvIntensity * (0.25f + 0.75f * legacyGloss));
        bool needEnvReflection = (envSmoothMask > 1e-4f);

        float3 R = float3(0.0f, 0.0f, 1.0f);
        float3 envGround = float3(0.0f, 0.0f, 0.0f);
        float3 envSkyZenith = float3(0.0f, 0.0f, 0.0f);
        float3 envHorizon = float3(0.0f, 0.0f, 0.0f);
        float3 envSky = float3(0.0f, 0.0f, 0.0f);
        float cloudCov = 0.0f;
        if (needEnvReflection)
        {
            envGround = uEepAmbientColorAndProbeAmb.xyz * float3(0.22f, 0.25f, 0.21f);
            envSkyZenith = max(uEepSkyZenithAndMoon.xyz * 1.28f, uEepAmbientColorAndProbeAmb.xyz * 0.58f);
            envHorizon = max(uEepSkyHorizonAndHaze.xyz * 1.15f, uEepAmbientColorAndProbeAmb.xyz * 0.72f);
            cloudCov = saturate(uEepCloudColorAndDensity.w);
            R = reflect(-V, specAaFilteredN);
            float reflUp = saturate(R.z * 0.5f + 0.5f);
            float reflHorizon = pow(1.0f - abs(R.z), 2.2f);
            envSky = lerp(envGround, envSkyZenith, smoothstep(0.28f, 0.82f, reflUp));
            envSky = lerp(envSky, envHorizon, reflHorizon * 0.62f);
            if (smoothness > 0.35f && R.z > -0.30f && R.z < 0.25f)
            {
                float canopyBand = smoothstep(-0.30f, -0.02f, R.z) * (1.0f - smoothstep(0.05f, 0.25f, R.z));
                float2 canopyProj = R.xy / (abs(R.z) + 0.38f);
                float2 canopyUv = canopyProj * 2.8f + float2(R.z * 1.7f, 2.3f);
                float canopyPattern = skyValueNoise(canopyUv) * 0.55f + skyValueNoise(canopyUv * 2.4f + float2(4.1f, 8.3f)) * 0.45f;
                float3 darkCanopyRock = uEepAmbientColorAndProbeAmb.xyz * lerp(float3(0.18f, 0.24f, 0.19f), float3(0.42f, 0.48f, 0.38f), canopyPattern);
                float canopyMask = smoothstep(0.28f, 0.76f, canopyPattern);
                envSky = lerp(envSky, darkCanopyRock, canopyBand * canopyMask * 0.38f * smoothness * (1.0f - specAaEnvFilter));
            }
            if (R.z > -0.05f && cloudCov > 0.02f)
            {
                float2 reflCloudUv = (R.xy / (abs(R.z) + 0.32f)) * 2.4f + float2(uCameraOriginAndTime.w * 0.015f, uCameraOriginAndTime.w * 0.010f);
                float cNoise = skyValueNoise(reflCloudUv) * 0.65f + skyValueNoise(reflCloudUv * 2.1f + float2(3.7f, 7.1f)) * 0.35f;
                float cMask = smoothstep(lerp(0.62f, 0.28f, cloudCov), 0.86f, cNoise) * smoothstep(-0.05f, 0.25f, R.z) * smoothness * (1.0f - specAaEnvFilter);
                float3 reflCloudCol = max(uEepCloudColorAndDensity.xyz * 1.25f, envHorizon * 0.85f);
                envSky = lerp(envSky, reflCloudCol, cMask * min(0.85f, cloudCov));
            }
            if (specAaEnvFilter > 0.0f)
            {
                float3 envPrefiltered = lerp(lerp(envGround, envSkyZenith, 0.55f), envHorizon, 0.42f);
                envSky = lerp(envSky, envPrefiltered, specAaEnvFilter * (isTwoSidedBlinnFoliage ? 0.28f : 0.82f));
            }
            float rDotL = dot(R, L);
            if (rDotL > 0.0f && shadowVis > 1e-4f)
            {
                float reflSunExp = lerp(96.0f, 6.0f, roughness);
                float reflSunNorm = (specAaEnvFilter > 0.0f)
                    ? ((reflSunExp + 2.0f) / max(lerp(96.0f, 6.0f, preSpecAaRoughness) + 2.0f, 8.0f))
                    : 1.0f;
                float reflSun = pow(saturate(rDotL), reflSunExp) * reflSunNorm;
                const float foliageSheenAtten = isTwoSidedBlinnFoliage ? (1.0f - 0.65f * specAaEnvFilter) : 1.0f;
                envSky += uEepSunColorAndIntensity.xyz * 2.25f * reflSun * (0.35f + 0.65f * smoothness) * shadowVis * foliageSheenAtten;
            }
        }
)") + std::string(R"(
        float localProbeAmbBoost = 0.0f;
        float localProbeWeight = 0.0f;
        uint probeCount = min((uint)(uLocalProbeCountAndParams.x + 0.5f), 8u);
        float probeMinCamDistSq = uLocalProbeCountAndParams.y;
        float probeMaxCamDistSq = min(16384.0f, uLocalProbeCountAndParams.z);
        if (probeCount > 0u &&
            camDistSq >= probeMinCamDistSq &&
            camDistSq <= probeMaxCamDistSq &&
            !(roughness >= 0.85f && metallic < 0.15f))
        {
            float accumW = 0.0f;
            float maxW = 0.0f;
            float3 accumProbeEnv = float3(0.0f, 0.0f, 0.0f);
            float accumAmbBoost = 0.0f;
            float3 locGround = envGround * float3(0.38f, 0.44f, 0.40f);
            float3 lcCol = max(uEepCloudColorAndDensity.xyz * 1.25f, envHorizon * 0.82f);
            float reflSunPow = lerp(84.0f, 6.0f, roughness);
            float2 locCloudTimeOffset = float2(uCameraOriginAndTime.w * 0.012f, uCameraOriginAndTime.w * 0.008f);
            float lcThresholdMin = lerp(0.62f, 0.28f, cloudCov);
            float lcBlendScale = min(0.85f, cloudCov);
            float3 probeSunScale = uEepSunColorAndIntensity.xyz * (2.05f * (0.35f + 0.65f * smoothness) * shadowVis);
            [loop]
            for (uint pi = 0u; pi < probeCount; ++pi)
            {
                float3 pCenter = uLocalProbePosAndRadius[pi].xyz;
                float pRadius = max(uLocalProbePosAndRadius[pi].w, 0.25f);
                float3 pExt = max(uLocalProbeExtentsAndAmbiance[pi].xyz, float3(0.25f, 0.25f, 0.25f));
                float rawAmb = uLocalProbeExtentsAndAmbiance[pi].w;
                bool isBox = (rawAmb >= 50.0f);
                float4 pInvQuat = uLocalProbeInvQuat[pi];
                float probeAmb = isBox ? (rawAmb - 100.0f) : rawAmb;
                float3 relPos = input.worldCamRel - pCenter;
                float3 localRelPos = isBox ? firedodoQuatRotate(pInvQuat, relPos) : relPos;
                float normDist = 2.0f;
                float cachedRelOrBoxLen = 0.0f;
                if (isBox)
                {
                    float3 q = abs(localRelPos) / pExt;
                    float boxMax = max(q.x, max(q.y, q.z));
                    if (boxMax < 1.08f)
                    {
                        cachedRelOrBoxLen = length(q);
                        normDist = boxMax;
                    }
                }
                else
                {
                    float relLenSq = dot(relPos, relPos);
                    float maxRad = pRadius * 1.05f;
                    if (relLenSq < maxRad * maxRad)
                    {
                        cachedRelOrBoxLen = sqrt(relLenSq);
                        normDist = cachedRelOrBoxLen / pRadius;
                    }
                }
                if (normDist < 1.05f)
                {
                    float w = saturate((1.05f - normDist) * 5.0f);
                    w = w * w * (3.0f - 2.0f * w);
                    if (w > 1e-4f)
                    {
                        if (needEnvReflection)
                        {
                            float3 R_local = R;
                            if (isBox)
                            {
                                float3 uPos = localRelPos / pExt;
                                float uPosLen = cachedRelOrBoxLen;
                                if (uPosLen > 0.88f && uPosLen > 1e-4f)
                                {
                                    uPos *= (0.88f / uPosLen);
                                }
                                float3 localR = firedodoQuatRotate(pInvQuat, R);
                                float3 uDir = normalize(localR / pExt);
                                float b = dot(uPos, uDir);
                                float c = dot(uPos, uPos) - 1.0f;
                                float disc = max(0.0f, b * b - c);
                                float tHit = max(0.01f, -b + sqrt(disc));
                                float3 hitUnit = uPos + uDir * tHit;
                                R_local = normalize(firedodoQuatRotate(float4(-pInvQuat.xyz, pInvQuat.w), hitUnit * pExt));
                            }
                            else
                            {
                                float relLen = cachedRelOrBoxLen;
                                float3 parallaxPos = (relLen > pRadius * 0.88f && relLen > 1e-4f)
                                    ? (relPos * ((pRadius * 0.88f) / relLen))
                                    : relPos;
                                float b = dot(parallaxPos, R);
                                float c = dot(parallaxPos, parallaxPos) - pRadius * pRadius;
                                float disc = max(0.0f, b * b - c);
                                float tHit = max(0.01f, -b + sqrt(disc));
                                float3 hitRel = parallaxPos + R * tHit;
                                R_local = normalize(hitRel);
                            }
                            float locUp = saturate(R_local.z * 0.5f + 0.5f);
                            float3 probeEnv = lerp(locGround, envSkyZenith, smoothstep(0.28f, 0.84f, locUp));
                            if (R_local.z > -0.35f && R_local.z < 0.25f)
                            {
                                float locBand = smoothstep(-0.35f, -0.02f, R_local.z) * (1.0f - smoothstep(0.05f, 0.25f, R_local.z));
                                float2 locProj = R_local.xy / (abs(R_local.z) + 0.36f);
                                float2 locDetailUv = locProj * 3.1f + float2(R_local.z * 2.1f, 5.7f);
                                float locDetail = skyValueNoise(locDetailUv) * 0.55f + skyValueNoise(locDetailUv * 2.4f + float2(1.9f, 6.3f)) * 0.45f;
                                float3 locRockCanopy = uEepAmbientColorAndProbeAmb.xyz * lerp(float3(0.18f, 0.24f, 0.19f), float3(0.42f, 0.48f, 0.38f), locDetail);
                                float canopySilhouette = smoothstep(0.28f, 0.76f, locDetail);
                                probeEnv = lerp(probeEnv, locRockCanopy, locBand * canopySilhouette * 0.42f);
                            }
                            if (R_local.z > -0.05f && cloudCov > 0.02f)
                            {
                                float2 locCloudUv = (R_local.xy / (abs(R_local.z) + 0.35f)) * 2.2f + locCloudTimeOffset;
                                float lcNoise = skyValueNoise(locCloudUv) * 0.65f + skyValueNoise(locCloudUv * 2.1f + float2(5.1f, 2.9f)) * 0.35f;
                                float lcMask = smoothstep(lcThresholdMin, 0.86f, lcNoise) * smoothstep(-0.05f, 0.25f, R_local.z) * smoothness;
                                probeEnv = lerp(probeEnv, lcCol, lcMask * lcBlendScale);
                            }
                            float locRDotL = dot(R_local, L);
                            if (locRDotL > 0.0f && shadowVis > 1e-4f)
                            {
                                float locReflSun = pow(saturate(locRDotL), reflSunPow);
                                probeEnv += probeSunScale * locReflSun;
                            }
                            float ambScale = clamp(0.92f + probeAmb * 0.22f, 0.68f, 1.45f);
                            accumProbeEnv += (probeEnv * ambScale * probeShadowMod) * w;
                        }
                        accumAmbBoost += clamp(probeAmb * 0.10f, 0.0f, 0.18f) * probeShadowMod * w;
                        accumW += w;
                        maxW = max(maxW, w);
                        if (accumW >= 0.98f)
                        {
                            break;
                        }
                    }
                }
            }
            if (accumW > 1e-4f)
            {
                if (needEnvReflection)
                {
                    float3 blendedProbeEnv = accumProbeEnv / accumW;
                    localProbeWeight = saturate(maxW);
                    envSky = lerp(envSky, blendedProbeEnv, localProbeWeight * 0.88f);
                }
                localProbeAmbBoost = accumAmbBoost / accumW;
            }
        }

        float pbrReflBoost = isSmoothHorizontalPond
            ? lerp(1.85f, 2.65f, smoothness)
            : (isPbrMat ? lerp(1.10f, 1.35f, max(metallic, smoothness * 0.65f)) : 0.55f);
        float envShadowAtten = lerp(isSmoothHorizontalPond ? 0.62f : (isPbrMat ? 0.48f : 0.28f), 1.0f, shadowVis);
        float3 envReflection = needEnvReflection
            ? (envSky * F * envSmoothMask * specAo * pbrReflBoost * envShadowAtten)
            : float3(0.0f, 0.0f, 0.0f);

        float hemi = isPbrMat ? saturate(N.z * 0.5f + 0.5f) : saturate(geomN.z * 0.5f + 0.5f);
        float3 skyAmbient = uEepAmbientColorAndProbeAmb.xyz;
        float3 groundAmbient = skyAmbient * float3(0.82f, 0.79f, 0.75f);
        float3 skyAmb = (lerp(groundAmbient, skyAmbient, hemi) + (isPbrMat ? localProbeAmbBoost : (localProbeAmbBoost * 0.35f))) * aoFactor;
        float3 sunColor = uEepSunColorAndIntensity.xyz * shadowVis;
        float3 kD = isPbrMat
            ? ((1.0f - F) * (1.0f - metallic))
            : saturate(1.0f - F * envSmoothMask * 0.5f);
        if (isSmoothHorizontalPond)
        {
            float pondReflectFactor = smoothstep(0.78f, 0.94f, smoothness);
            kD *= lerp(1.0f, 0.35f, pondReflectFactor);
        }

        if (useLinearMeshAlbedo)
        {
            skyAmb = firedodoSrgbToLinearRgb(max(skyAmb, 0.0f));
            sunColor = firedodoSrgbToLinearRgb(max(sunColor, 0.0f));
            envReflection = firedodoSrgbToLinearRgb(max(envReflection, 0.0f));
        }
)") + std::string(R"(
#ifdef FIREDODO_SM66_BINDLESS
#if !defined(FIREDODO_SPEC_KIND) || (FIREDODO_SPEC_KIND != 1)
        if (needEnvReflection && !isTerrainMat)
        {
            const uint activeMultiProbeFallbackCount = min(uPunctualAndWaveBCounts.z, 16u);
            const float fallbackProbeRadius = uReflectionProbePosRadius.w;
            const bool fallbackProbe0Valid = isBindlessCapturedIblActive() &&
                fallbackProbeRadius > 0.0f && isfinite(fallbackProbeRadius) && uReflectionProbeParams.z > 0.5f;
            if (fallbackProbe0Valid || activeMultiProbeFallbackCount > 0u)
            {
                const float3 reflWeight = max(F * envSmoothMask * specAo, float3(1e-4f, 1e-4f, 1e-4f));
                float3 probeLinRad = useLinearMeshAlbedo
                    ? max(envReflection / reflWeight, 0.0f)
                    : firedodoSrgbToLinearRgb(max(envReflection / reflWeight, 0.0f));
                float3 probeLinIrr = useLinearMeshAlbedo ? skyAmb : firedodoSrgbToLinearRgb(max(skyAmb, 0.0f));
                const float fallbackProbeAmb = max(0.0f, uReflectionProbeParams.w);
                bool hasFallbackProbeRad = false;
                if (fallbackProbe0Valid)
                {
                    const float3 pOff = (input.worldCamRel - uReflectionProbePosRadius.xyz) / fallbackProbeRadius;
                    const float pOffSq = dot(pOff, pOff);
                    if (pOffSq < 1.0f && dot(R, R) > 1e-8f)
                    {
                        const float pW = 1.0f - smoothstep(0.64f, 1.0f, pOffSq);
                        const float3 ray = normalize(R);
                        const float projR = dot(pOff, ray);
                        const float sExit = sqrt(max(0.0f, projR * projR + 1.0f - pOffSq)) - projR;
                        const float pLod = roughness * max(0.0f, uReflectionProbeParams.x);
                        const float3 cRad = max(0.0f, firedodoSampleReflProbeCubeLevel(pOff + sExit * ray, pLod).rgb);
                        probeLinRad = lerp(probeLinRad, cRad, pW);
                        hasFallbackProbeRad = (pW > 1e-4f);
                    }
                }
                if (activeMultiProbeFallbackCount > 0u)
                {
                    const float mpFallbackW = firedodoEvaluateBindlessMultiProbes(
                        input.worldCamRel,
                        R,
                        N,
                        roughness,
                        fallbackProbeAmb,
                        true,
                        probeLinIrr,
                        0.0f,
                        probeLinRad,
                        probeLinIrr);
                    hasFallbackProbeRad = hasFallbackProbeRad || (mpFallbackW > 1e-4f);
                }
                if (hasFallbackProbeRad)
                {
                    float3 probeEnvTerm = probeLinRad * F * envSmoothMask * specAo;
                    if (!useLinearMeshAlbedo)
                    {
                        probeEnvTerm = firedodoLinearToSrgbRgb(max(probeEnvTerm, 0.0f));
                    }
                    envReflection = probeEnvTerm;
                }
            }
        }
        float3 mirrorLinFallback = float3(0.0f, 0.0f, 0.0f);
        float mirrorBlendFallback = 0.0f;
        if (firedodoSamplePlanarHeroMirror(input.worldCamRel, geomN, N, planarSampleRoughness, matFlags, isTerrainMat, mirrorLinFallback, mirrorBlendFallback))
        {
            const float fbMaxAlb = max(albedo.r, max(albedo.g, albedo.b));
            const bool isFbLegacyDaeAlpha = isGltfPbr && (outAlpha < 0.98f) && (outAlpha <= 0.26f) &&
                (fbMaxAlb <= 0.05f) && ((matFlags & 2u) != 0u) && (uMaterialParams.y < 0.05f) && (metallic >= 0.50f);
            const bool isFbDarkDiel = isGltfPbr && (outAlpha >= 0.98f) && (metallic < 0.25f) &&
                (fbMaxAlb <= 0.05f) && (planarSampleRoughness <= 0.12f);
            const bool allowFbMirror = !isGltfPbr || (metallic >= 0.50f) || isFbDarkDiel;
            if (allowFbMirror)
            {
                if (legacyPlanarEnvWeight > 0.0f)
                {
                    mirrorBlendFallback *= legacyPlanarEnvWeight;
                }
                const float mirrorSmooth = 1.0f - smoothstep(0.04f, 0.22f, planarSampleRoughness);
                const float mirrorReflAmt = saturate(mirrorBlendFallback * mirrorSmooth * 0.94f);
                const bool useFbFloor = !isGltfPbr || isFbLegacyDaeAlpha || isFbDarkDiel;
                const float3 mirrorF = useFbFloor
                    ? lerp(F, max(F, float3(0.90f, 0.90f, 0.92f) * mirrorReflAmt), mirrorBlendFallback * mirrorSmooth)
                    : F;
                float3 mirrorEnvTerm = mirrorLinFallback * mirrorF * specAo;
                if (!useLinearMeshAlbedo)
                {
                    mirrorEnvTerm = firedodoLinearToSrgbRgb(mirrorEnvTerm);
                }
                envReflection = lerp(envReflection, mirrorEnvTerm, mirrorBlendFallback * mirrorSmooth);
                if (useFbFloor)
                {
                    kD *= (1.0f - 0.96f * mirrorReflAmt);
                    if (!isTerrainMat && mirrorBlendFallback > 0.05f && outAlpha < 0.98f &&
                        (isFbLegacyDaeAlpha || (!isGltfPbr && legacyEnvIntensity >= 0.25f && outAlpha <= 0.26f && fbMaxAlb <= 0.25f)))
                    {
                        kD *= outAlpha;
                        outAlpha = max(outAlpha, saturate(mirrorReflAmt * 0.75f));
                    }
                }
            }
        }
#endif
#endif

        lit = albedo * kD * (skyAmb + sunColor * NdotL) + spec * sunColor + envReflection + emissiveTexRgb;
        if (!isGltfPbr && emissiveBoost > 0.5f && (matFlags & 1024u) == 0u)
        {
            lit = max(lit, albedo);
        }
        sssSunLin = firedodoSrgbToLinearRgb(max(uEepSunColorAndIntensity.xyz, 0.0f));
        sssAmbLin = useLinearMeshAlbedo ? max(skyAmb, 0.0f) : firedodoSrgbToLinearRgb(max(skyAmb, 0.0f));
    }

    if (litParticleActive)
    {
        const float3 linAlbParticle = useLinearMeshAlbedo ? albedo : firedodoSrgbToLinearRgb(max(albedo, 0.0f));
        const float3 particleLitLin = firedodoEvalLitParticleSurface(
            linAlbParticle,
            N,
            V,
            L,
            sssAmbLin,
            sssSunLin,
            shadowVis) + emissiveTexRgb;
        lit = useLinearMeshAlbedo
            ? max(0.0f, particleLitLin)
            : firedodoLinearToSrgbRgb(max(0.0f, particleLitLin));
    }
    else if (!isParticle && ((uPunctualAndWaveBCounts.w & 2097152u) != 0u))
    {
        const float3 linAlbForSss = useLinearMeshAlbedo ? albedo : firedodoSrgbToLinearRgb(max(albedo, 0.0f));
        const float3 sssAdd = isRiggedTwoSidedCard
            ? float3(0.0f, 0.0f, 0.0f)
            : firedodoEvalSubsurfaceScattering(
            linAlbForSss,
            skinDiffN,
            V,
            L,
            sssSunLin,
            shadowVis,
            isGltfPbr ? metallic : 0.0f,
            isGltfPbr ? roughness : 0.5f,
            isTwoSidedBlinnFoliage || isPbrCutoutFoliage,
            ((matFlags & 128u) != 0u) && !furShellActive,
            skinClass,
            skinCurvature);
        float3 skinAdd = sssAdd * leafLike;
#ifndef FIREDODO_ALPHA_NO_RIGGED
        if (!isRiggedTwoSidedCard && !furShellActive && ((matFlags & 128u) != 0u) && (skinClass < 2u) &&
            uSkinDetailParams.x > 1e-3f && dot(geomN, L) < 0.08f && skinCurvature > 0.30f)
        {
            const float transWeight = firedodoSkinScatterWeight(
                skinClass, linAlbForSss, isGltfPbr ? roughness : 0.5f,
                isGltfPbr ? saturate(1.0f - metallic * 4.0f) : 1.0f);
            if (transWeight > 0.01f)
            {
                const float earThickM = computeDirectionalSkinThicknessCsm(input.worldCamRel, geomN, L, skinCurvature);
                if (earThickM > 0.0f)
                {
                    const float earCurvGate = smoothstep(0.30f, 0.72f, skinCurvature);
                    skinAdd += firedodoSkinTransmissionTerm(geomN, V, L, earThickM) * linAlbForSss * sssSunLin *
                        (transWeight * uSkinDetailParams.x * earCurvGate * sunCloudVis);
                }
            }
        }
#endif
        if (skinGloss > 1e-3f)
        {
            const float3 skinSunGloss = sssSunLin * (shadowVis * skinGloss * firedodoSkinGlossTerm(skinGlossN, V, L, skinGlossVar));
            skinAdd += skinSunGloss + skinEnvLin;
            skinDirectSpecLin += skinSunGloss;
            splitSpecIbl += skinEnvLin;
        }
        if (skinSheenWeight > 1e-3f)
        {
            const float3 fuzzSun = firedodoSkinSheenTerm(geomN, V, L, linAlbForSss) * (shadowVis * skinSheenWeight) * sssSunLin;
            const float3 fuzzEnv = firedodoSkinEnvSheen(max(dot(geomN, V), 0.02f), linAlbForSss) * sssAmbLin *
                (skinSheenWeight * matAoFactor * lerp(0.18f, 1.0f, shadowVis));
            skinAdd += fuzzSun + fuzzEnv;
            skinDirectSpecLin += fuzzSun;
            skinFuzzEnvLin = fuzzEnv;
            splitSpecIbl += fuzzEnv;
        }
        if (useLinearMeshAlbedo)
        {
            lit += skinAdd;
        }
        else if (dot(skinAdd, float3(1.0f, 1.0f, 1.0f)) > 1e-6f)
        {
            lit = firedodoLinearToSrgbRgb(firedodoSrgbToLinearRgb(max(lit, 0.0f)) + skinAdd);
        }
    }
)") + std::string(R"(
#ifdef FIREDODO_SM66_BINDLESS
    if (eyeGloss > 1e-3f)
    {
        const float3 effEyeEnvLin = eyeEnvLin * hairOverlaySpecOcc;
        const float3 eyeAdd = sssSunLin * (shadowVis * eyeGloss * firedodoEyeGlossTerm(geomN, V, L, eyeGlossVar)) + effEyeEnvLin;
        splitSpecIbl += effEyeEnvLin;
        if (useLinearMeshAlbedo)
        {
            lit += eyeAdd;
        }
        else if (dot(eyeAdd, float3(1.0f, 1.0f, 1.0f)) > 1e-6f)
        {
            lit = firedodoLinearToSrgbRgb(firedodoSrgbToLinearRgb(max(lit, 0.0f)) + eyeAdd);
        }
    }
    if (hairAnisoStrength > 1e-3f)
    {
        const float3 rawHairLinAlb = useLinearMeshAlbedo ? albedo : firedodoSrgbToLinearRgb(max(albedo, 0.0f));
        const float3 hairLinAlb = hasHairFilteredAlb ? lerp(rawHairLinAlb, hairFilteredLinAlb, 0.85f) : rawHairLinAlb;
        const float hairRough = isGltfPbr ? roughness : clamp(0.40f - legacyGloss * 0.16f, 0.24f, 0.40f);
        const float3 effHairEnvLin = hairEnvLin * hairOverlaySpecOcc;
        const float3 hairEvalN = isGltfPbr ? hairSmoothN : normalize(lerp(geomN, hairSmoothN, 0.55f));
        const float3 hairAdd = firedodoEvalHairAnisotropicSpec(
            hairEvalN, hairTangent, V, L, hairLinAlb, hairRough, hairStrandShift, hairAnisoStrength, sssSunLin, shadowVis) + effHairEnvLin;
        splitSpecIbl += effHairEnvLin;
        if (useLinearMeshAlbedo)
        {
            lit += hairAdd;
        }
        else if (dot(hairAdd, float3(1.0f, 1.0f, 1.0f)) > 1e-6f)
        {
            lit = firedodoLinearToSrgbRgb(firedodoSrgbToLinearRgb(max(lit, 0.0f)) + hairAdd);
        }
    }
#ifdef FIREDODO_FUR_SHELL_PASS
    if (furShellActive && furEffStr > 1e-3f)
    {
        const float3 furSunSheen = firedodoEvalFurCharlieSheen(
            geomN, V, L, furBaseLinAlb, furHeightH, furSheenRough, furEffStr) * (sssSunLin * shadowVis);
        const float3 furIblSheen = firedodoEvalFurSheenIbl(
            geomN, V, furBaseLinAlb, furHeightH, sssAmbLin, matAoFactor * gtaoAo, furEffStr) * hairOverlaySpecOcc;
        const float furRawNl = dot(N, L);
        const float furWrapDiff = max(0.0f, (furRawNl + 0.30f) / 1.30f) - saturate(furRawNl);
        const float3 furWrapAdd = furBaseLinAlb * sssSunLin * (furWrapDiff * 0.36f * furRootAo * shadowVis * saturate(furEffStr));
        const float3 furSleekAdd = firedodoEvalFurSleekCoatLobe(
            N, V, L, furBaseLinAlb, furHeightH, furSleekHint, furEffStr) * (sssSunLin * shadowVis);
        const float3 furAdd = furSunSheen + furIblSheen + furWrapAdd + furSleekAdd;
        // Never add Charlie microfiber velvet sheen to splitSpecIbl: DXR specular ray tracing cannot
        // synthesize microfiber backscattering and PSDxrHdrComposite would subtract splitSpecIbl out!
        if (useLinearMeshAlbedo)
        {
            lit += furAdd;
        }
        else if (dot(furAdd, float3(1.0f, 1.0f, 1.0f)) > 1e-6f)
        {
            lit = firedodoLinearToSrgbRgb(firedodoSrgbToLinearRgb(max(lit, 0.0f)) + furAdd);
        }
    }
#endif
#endif

#ifdef FIREDODO_SM66_BINDLESS
    // Wildfire R154 + R159e + I5/I7: When ReSTIR DI handles opaque/masked local lights with hardware DXR shadows,
    // skip unshadowed raster direct punctual lights on dry opaque/masked surfaces while preserving:
    //  - light scattering in PBR skin (I5/F11), and
    //  - submerged surfaces viewed from above water where PSWaterMain optical depth drops ReSTIR (I7).
    const float3 puncWorldPos = input.worldCamRel + uCameraOriginAndTime.xyz;
    const float puncWaterZ = firedodoResolveWaterHeightAtWorldXY(puncWorldPos.xy);
    const bool puncCamInDryExcl = isCameraInWaterExclusion();
    const bool puncCamUnderwater = !puncCamInDryExcl &&
        ((((uEepCelestialAndWaterFlags.w & 1u) != 0u) && (uEepCelestialAndWaterFlags.z != 0u)) ||
         (uCameraOriginAndTime.z < puncWaterZ));
    const float puncSubmergedDepth = (!puncCamUnderwater && !puncCamInDryExcl)
        ? max(0.0f, puncWaterZ - puncWorldPos.z)
        : 0.0f;
    const float puncSubmergedRasterW = (puncSubmergedDepth > 0.02f)
        ? smoothstep(0.0f, 0.35f, puncSubmergedDepth)
        : 0.0f;
    const bool restirDiHandlesOpaquePunctual =
        ((uPunctualAndWaveBCounts.w & 33554432u) != 0u) &&
        ((matFlags & 16u) == 0u) &&
        !isParticle &&
        ((uPassModeAndFlags & 262144u) == 0u) &&
        ((uPassModeAndFlags & 0xFFu) != 6u) &&
        (puncSubmergedRasterW < 0.999f);
#ifdef FIREDODO_ALPHA_NO_RIGGED
    const bool punctualAllowSkin = false;
#else
    const bool punctualAllowSkin = !isParticle && !isRiggedTwoSidedCard && !furShellActive && ((matFlags & 128u) != 0u);
#endif
    const bool punctualAllowFoliage = !isParticle && (isTwoSidedBlinnFoliage || isPbrCutoutFoliage);
    // Old-style skin and verified PBR skin (skinClass == 1, dielectric, roughness > 0.18) get their lamp
    // scattering, dual-lobe shine and peach fuzz from traced lamps behind real shadows. Unverified PBR Guess stays here.
    const bool pbrSkinHandledByRestir = isGltfPbr && (skinClass == 1u) && (metallic < 0.15f) && (roughness > 0.18f);
    const bool rasterLampSkin = punctualAllowSkin && isGltfPbr && (skinClass < 2u) && !pbrSkinHandledByRestir;
    // Leaves need nothing here: the traced lamps light them from behind too, with a shadow ray.
    const bool rasterLampScatter = restirDiHandlesOpaquePunctual && rasterLampSkin;
    const bool partialSubmergedDirect =
        restirDiHandlesOpaquePunctual && (puncSubmergedRasterW > 0.001f);
    if (hasPunctualLights && (!restirDiHandlesOpaquePunctual || rasterLampScatter || partialSubmergedDirect))
    {
        const float3 linAlbForPunctual = useLinearMeshAlbedo ? albedo : firedodoSrgbToLinearRgb(max(albedo, 0.0f));
        const float3 linSpecTintForPunctual = !isGltfPbr
            ? firedodoSrgbToLinearRgb(max(specTint, 0.0f))
            : float3(1.0f, 1.0f, 1.0f);
        float3 puncSkinDirectSpec = float3(0.0f, 0.0f, 0.0f);
        float3 punctualHdr = firedodoEvaluateBindlessPunctualLightsEx(
            input.worldCamRel,
            skinDiffN,
            V,
            linAlbForPunctual,
            linSpecTintForPunctual,
            isGltfPbr ? roughness : saturate(1.0f - legacyGloss),
            isGltfPbr ? metallic : 0.0f,
            isGltfPbr,
            isTwoSidedBlinnFoliage || litParticleActive,
            punctualAllowSkin,
            punctualAllowFoliage,
            restirDiHandlesOpaquePunctual && !partialSubmergedDirect,
            skinClass,
            skinGloss,
            skinGlossN,
            skinGlossVar,
            air.lampShare,
            litParticleActive ? 1.0f : leafLike,
            hairAnisoStrength,
            hairTangent,
            hairStrandShift,
            skinSheenWeight,
            skinCurvature,
            geomN,
            air.lampUvPlaceTrust,
            input.positionCS,
            eyeGloss,
            eyeGlossVar,
            puncSkinDirectSpec
#ifdef FIREDODO_FUR_SHELL_PASS
            , furShellActive ? furEffStr : 0.0f,
            furHeightH,
            furSheenRough,
            furBaseLinAlb
#endif
        );
        if (partialSubmergedDirect)
        {
            const float puncSubScale = rasterLampScatter ? max(puncSubmergedRasterW, 0.5f) : puncSubmergedRasterW;
            punctualHdr *= puncSubScale;
            puncSkinDirectSpec *= puncSubScale;
        }
        skinDirectSpecLin += puncSkinDirectSpec;
        if (useLinearMeshAlbedo)
        {
            lit += punctualHdr;
        }
        else if (dot(punctualHdr, float3(1.0f, 1.0f, 1.0f)) > 1e-6f)
        {
            lit = firedodoLinearToSrgbRgb(firedodoSrgbToLinearRgb(max(lit, 0.0f)) + punctualHdr);
        }
    }
#endif

    if (useCoherentA4Pbr && a4ClassicMode)
    {
        // softenLightF.glsl:1016 & pbralphaF.glsl:221 outer classic_mode final_scale (applied BEFORE water/air fog)
        lit *= 1.1f;
        splitDiffAmb *= 1.1f;
        splitSpecIbl *= 1.1f;
        skinFuzzEnvLin *= 1.1f;
        skinDirectSpecLin *= 1.1f;
    }

    float camWorldZ = uCameraOriginAndTime.z;
    const float3 fragWorldPos = input.worldCamRel + uCameraOriginAndTime.xyz;
)") + std::string(R"(
    // Directional Return-Stroke lightning illumination on outdoor world surfaces facing lightningDirXY
    if (uWeatherVolCloudAndLightningParams.y > 1e-3f && !isParticle && !isExplicitMirrorFrag)
    {
        const float flashStr = saturate(uWeatherVolCloudAndLightningParams.y);
        const float flashShelter = firedodoEvalWeatherShelterExposure(fragWorldPos);
        if (flashShelter > 1e-3f)
        {
            const float3 boltL = normalize(float3(uWeatherVolCloudAndLightningParams.z, uWeatherVolCloudAndLightningParams.w, 0.42f));
            const float boltNdotL = saturate(dot(N, boltL));
            const float boltHemi = saturate(N.z * 0.45f + 0.55f);
            const float3 linAlbFlash = useLinearMeshAlbedo ? albedo : firedodoSrgbToLinearRgb(max(albedo, 0.0f));
            const float3 boltCol = float3(0.72f, 0.84f, 1.00f);
            const float3 boltDiff = linAlbFlash * (1.0f - (isGltfPbr ? metallic : 0.0f) * 0.85f) * (boltNdotL * 0.68f + boltHemi * 0.14f);
            const float3 boltH = normalize(boltL + V);
            const float boltSpecPow = exp2(6.5f * saturate(1.0f - roughness) + 1.5f);
            const float boltSpec = pow(saturate(dot(N, boltH)), boltSpecPow) * saturate(1.0f - roughness) * boltNdotL * 0.35f;
            const float3 flashAdd = boltCol * (boltDiff + boltSpec) * (flashStr * flashStr * flashShelter * 1.15f);
            if (useLinearMeshAlbedo)
            {
                lit += flashAdd;
            }
            else
            {
                lit = firedodoLinearToSrgbRgb(firedodoSrgbToLinearRgb(max(lit, 0.0f)) + flashAdd);
            }
        }
    }
    float fragWorldZ = fragWorldPos.z;
    float waterHeightZ = firedodoResolveWaterHeightAtWorldXY(fragWorldPos.xy);
    const bool camInDryWaterExcl = isCameraInWaterExclusion();
#ifdef FIREDODO_SM66_BINDLESS
    const bool allowSubmergedFragFog = ((uPunctualAndWaveBCounts.w & 2u) == 0u) && ((uPassModeAndFlags & 16384u) == 0u);
#else
    const bool allowSubmergedFragFog = true;
#endif
    float3 uwFogLin = float3(0.0f, 0.0f, 0.0f);
    float uwKd = 0.0f, uwKdAbove = 0.0f, uwKs = 0.0f, uwE0 = 0.0f;
    bool camUnderwater = false;
    firedodoResolveStockWaterFogParams(uwFogLin, uwKd, uwKdAbove, uwKs, uwE0, camUnderwater);
    camUnderwater = camUnderwater && !camInDryWaterExcl;
    const bool applyUwHere = !camInDryWaterExcl &&
        ((camUnderwater && fragWorldZ <= waterHeightZ) ||
         (!camUnderwater && allowSubmergedFragFog && fragWorldZ < waterHeightZ - 0.03f));
    if (applyUwHere)
    {
        const float dist = camDistSq * invCamDist;
        const float rayDirZ = input.worldCamRel.z * invCamDist;
        float waterPathLen = dist;
        float activeKd = uwKd;
        float activeE0 = uwE0;
        if (!camUnderwater)
        {
            const float subFrac = saturate((waterHeightZ - fragWorldZ) / max(camWorldZ - fragWorldZ, 1e-4f));
            waterPathLen = dist * subFrac;
            activeKd = uwKdAbove;
            activeE0 = 0.0f;
        }
        const bool useOpaquePow17 = (outAlpha >= 0.999f) && ((matFlags & 16u) == 0u);
        float3 litLin = useLinearMeshAlbedo ? max(lit, 0.0f) : firedodoSrgbToLinearRgb(max(lit, 0.0f));
        if ((uPunctualAndWaveBCounts.w & 32768u) != 0u && isTerrainMat)
        {
            const float3 uwCaustics = firedodoEvalWaterCausticsLinear(fragWorldPos, waterHeightZ, camUnderwater, shadowVis);
            litLin *= 1.0f + uwCaustics;
        }
        litLin = firedodoApplyStockWaterFogStepLinear(litLin, waterPathLen, rayDirZ, uwFogLin, activeKd, uwKs, activeE0, useOpaquePow17);
        const float uwSpecAtten = (waterPathLen > 1e-6f && activeKd > 1e-7f)
            ? exp(clamp((useOpaquePow17 ? -0.0343446024f : -0.0202027073f) * max(waterPathLen, 0.0f) * activeKd, -40.0f, 0.0f))
            : 1.0f;
        skinDirectSpecLin *= uwSpecAtten;
        if (useLinearMeshAlbedo)
        {
            lit = litLin;
        }
        else
        {
#ifdef FIREDODO_HDR_WORLD_RTV
#if defined(FIREDODO_SM66_BINDLESS) && !defined(FIREDODO_ALPHA_PASS_ONLY)
            if (!emitDualSrcGlow && writeHdrGlowToAlpha && uDxrPhase2Params.z > 0.5f &&
                !isParticle && skinClass == 1u &&
                ((uPassModeAndFlags & 262144u) == 0u) && ((uPassModeAndFlags & 0xFFu) < 4u))
            {
                const uint skinSpecSlotUw = uint(uDxrPhase2Params.z + 0.5f);
                RWTexture2D<float3> uSkinDirectSpecUw = ResourceDescriptorHeap[uSrvHeapFrameBase + skinSpecSlotUw];
                const float3 safeDirectSpecUw = all(isfinite(skinDirectSpecLin))
                    ? clamp(skinDirectSpecLin, float3(0.0f, 0.0f, 0.0f), float3(65000.0f, 65000.0f, 65000.0f))
                    : float3(0.0f, 0.0f, 0.0f);
                uSkinDirectSpecUw[uint2(input.positionCS.xy)] = safeDirectSpecUw;
            }
#endif
            firedodoApplySoftParticleFade(softParticleFade, litLin, outAlpha, hdrGlowMask);
            outHdrGlowMask = saturate(hdrGlowMask);
            return float4(firedodoSanitizeHdrRgb(litLin), writeHdrGlowToAlpha ? outHdrGlowMask : outAlpha);
#else
            lit = firedodoLinearToSrgbRgb(litLin);
#endif
        }
    }
    else if (!camUnderwater && camDistSq > 25600.0f && emissiveBoost <= 0.5f && uMaterialParams.w <= 0.5f)
    {
        float fogDist = (camDistSq * invCamDist) - 160.0f;
        float fogFactor = saturate(1.0f - exp(-fogDist * 0.0020f * clamp(uEepSkyHorizonAndHaze.w, 0.25f, 2.5f)));
        const float3 hazeRgb = useCoherentA4Pbr
            ? a4LinearHorizonFog
            : (useLinearMeshAlbedo ? firedodoSrgbToLinearRgb(saturate(uEepSkyHorizonAndHaze.xyz)) : uEepSkyHorizonAndHaze.xyz);
        lit = lerp(lit, hazeRgb, fogFactor * 0.14f);
        splitDiffAmb *= (1.0f - fogFactor * 0.14f);
        splitSpecIbl *= (1.0f - fogFactor * 0.14f);
        skinFuzzEnvLin *= (1.0f - fogFactor * 0.14f);
        skinDirectSpecLin *= (1.0f - fogFactor * 0.14f);
    }

#ifdef FIREDODO_HDR_WORLD_RTV
#if defined(FIREDODO_SM66_BINDLESS) && !defined(FIREDODO_ALPHA_PASS_ONLY)
    // Skin Steg 4: Write direct-only skin specular + peach fuzz (no env IBL) strictly on verified skinClass == 1
    // so SSSS-H/V separates crisp pore highlights from dermal diffusion without affecting non-skin bandwidth.
    if (!emitDualSrcGlow && writeHdrGlowToAlpha && uDxrPhase2Params.z > 0.5f &&
        !isParticle && skinClass == 1u &&
        ((uPassModeAndFlags & 262144u) == 0u) && ((uPassModeAndFlags & 0xFFu) < 4u))
    {
        const uint skinSpecSlot = uint(uDxrPhase2Params.z + 0.5f);
        RWTexture2D<float3> uSkinDirectSpec = ResourceDescriptorHeap[uSrvHeapFrameBase + skinSpecSlot];
        const float3 safeDirectSpec = all(isfinite(skinDirectSpecLin))
            ? clamp(skinDirectSpecLin, float3(0.0f, 0.0f, 0.0f), float3(65000.0f, 65000.0f, 65000.0f))
            : float3(0.0f, 0.0f, 0.0f);
        uSkinDirectSpec[uint2(input.positionCS.xy)] = safeDirectSpec;
    }
    // I16: Never write main-view indirect split targets during planar mirror pass (bit 262144u).
    if (!emitDualSrcGlow && writeHdrGlowToAlpha && uDxrPhase2Params.x > 0.5f && useLinearMeshAlbedo && !applyUwHere &&
        ((uPassModeAndFlags & 262144u) == 0u))
    {
        RWTexture2D<float4> uSplitDiff = ResourceDescriptorHeap[uSrvHeapFrameBase + 8208u];
        RWTexture2D<float4> uSplitSpec = ResourceDescriptorHeap[uSrvHeapFrameBase + 8209u];
        const uint2 splitPx = uint2(input.positionCS.xy);
        // Match lit_bindless.cpp: encode 2.0f in uSplitDiff.a for rigged avatar body/head/eyes/clothes
        // (including BoM AlphaMask meshes) so PSDxrHdrComposite applies the same rigged GI floor across
        // opaque addons and alpha-masked body/head surfaces.
        // The final mix has to know how light it is here, whatever the colour of the surface.
        const float ambLuma = dot(sssAmbLin, float3(0.2126f, 0.7152f, 0.0722f)) * (a4ClassicMode ? 1.1f : 1.0f);
        uSplitDiff[splitPx] = float4(
            max(splitDiffAmb, 0.0f), (isRiggedSurfLit ? 2.0f : 1.0f) + firedodoAlphaOfLuma(ambLuma));
        // Alpha in [2.0..2.5] marks skin and encodes the peach-fuzz share of splitSpecIbl so PSDxrHdrComposite
        // keeps peach fuzz (dimmed by room darkness) even when glossy PBR skin traces RT reflections;
        // (2.5..3.5] encodes continuous hair specular protection weight (2.5 + hairProtectW).
        const float specIblLuma = dot(max(splitSpecIbl, 0.0f), float3(0.2126f, 0.7152f, 0.0722f));
        const float fuzzEnvLuma = dot(max(skinFuzzEnvLin, 0.0f), float3(0.2126f, 0.7152f, 0.0722f));
        const float skinFuzzTag = 2.0f + ((specIblLuma > 1e-6f) ? (saturate(fuzzEnvLuma / specIblLuma) * 0.5f) : 0.0f);
        const float splitSpecTag = (hairProtectW > 1e-3f)
            ? (2.5f + hairProtectW)
            : ((skinEnvGlossWeight > 1e-3f || skinSheenWeight > 1e-3f) ? skinFuzzTag : 1.0f);
        uSplitSpec[splitPx] = float4(max(splitSpecIbl, 0.0f), splitSpecTag);
    }
#endif
    float3 finalHdrRgb = useLinearMeshAlbedo ? max(lit, 0.0f) : firedodoSrgbToLinearRgb(saturate(lit));
#if defined(FIREDODO_SM66_BINDLESS) && !defined(FIREDODO_OPAQUE_MASK_PASS_ONLY)
    const float glassGeomCurv = length(fwidth(geomN));
    // Strictly require genuinely glossy/reflective glass (never matte/normal-mapped sheer curtains or fabric).
    // Skip air-to-glass refraction on submerged PreWater/underwater fragments: Pass_Water already refracts
    // underwater surfaces and sampling pre-water 8214u bends upward across the waterline into bright sky/air.
    if (emitDualSrcGlow && !writeHdrGlowToAlpha && !isParticle && !isTerrainMat && !isExplicitMirrorFrag &&
        !applyUwHere &&
        ((matFlags & 16u) != 0u) && ((matFlags & 128u) == 0u) &&
        ((uPassModeAndFlags & (16384u | 262144u | 2097152u | 4194304u)) == 0u) &&
        (uSkinLookParams.z > 1e-3f) &&
        (outAlpha > 0.03f && outAlpha < 0.88f) && isGlassMaterial &&
        ((isGltfPbr && metallic < 0.30f && roughness < 0.30f) ||
         (!isGltfPbr && (legacyEnvIntensity >= 0.22f || legacyGloss >= 0.52f))))
    {
        const float3 glassLinAlb = useLinearMeshAlbedo ? max(albedo, 0.0f) : firedodoSrgbToLinearRgb(saturate(albedo));
        const float glassRough = isGltfPbr
            ? roughness
            : ((legacyGloss > 0.05f) ? saturate(1.0f - legacyGloss) * 0.35f : 0.02f);
        firedodoApplyGlassScreenSpaceRefraction(
            input.positionCS.xy, input.worldCamRel, geomN, N, V, glassLinAlb, glassRough, uSkinLookParams.z, outAlpha, glassGeomCurv);
    }
#ifndef FIREDODO_ALPHA_PASS_ONLY
    if (!writeHdrGlowToAlpha && !camUnderwater && ((matFlags & 16u) != 0u))
    {
        finalHdrRgb = firedodoApplyVolFogFroxel3dLinear(finalHdrRgb, input.positionCS.xy, camDistSq * invCamDist, 1.0f);
    }
#endif
#endif
    firedodoApplySoftParticleFade(softParticleFade, finalHdrRgb, outAlpha, hdrGlowMask);
    outHdrGlowMask = saturate(hdrGlowMask);
    const float finalHdrAlpha = writeHdrGlowToAlpha ? outHdrGlowMask : outAlpha;
    return float4(firedodoSanitizeHdrRgb(finalHdrRgb), finalHdrAlpha);
#elif defined(FIREDODO_PBR_SDR_COLOR) && defined(FIREDODO_SDR_WORLD_RTV)
    float3 mapped = saturate(lit);
    if (!isGltfPbr) mapped = firedodoSdrDecodeRgb(mapped);
    firedodoApplySoftParticleFade(softParticleFade, mapped, outAlpha, hdrGlowMask);
    return float4(mapped, outAlpha);
#else
    float3 mapped = isGltfPbr ? firedodoLinearToSrgbRgb(lit) : saturate(lit);
    firedodoApplySoftParticleFade(softParticleFade, mapped, outAlpha, hdrGlowMask);
    return float4(mapped, outAlpha);
#endif
#endif // !FIREDODO_ALPHA_UNLIT_FAST
}

float4 shadeLitMeshCommon(
    VS3DOut input,
    float2 baseUv,
    float3 baseRgb,
    float texAlpha,
    float outAlpha,
    uint matFlags,
    float3 rawFilteredBaseRgb,
    bool isParticle = false,
    bool writeHdrGlowToAlpha = false,
    bool isFrontFace = true)
{
    float unusedGlowMask = 0.0f;
    return shadeLitMeshCommonWithGlow(
        input, baseUv, baseRgb, texAlpha, outAlpha, matFlags, rawFilteredBaseRgb,
        isParticle, writeHdrGlowToAlpha, isFrontFace, false, unusedGlowMask);
}
)") + std::string(R"(
#if defined(FIREDODO_LIT_ZERO_WRITE) || defined(FIREDODO_PLANAR_MIRROR_OPAQUE)
[earlydepthstencil]
#endif
float4 PSLitOpaqueMain(VS3DOut input, bool isFrontFace : SV_IsFrontFace) : SV_Target0
{
#ifdef FIREDODO_SM66_BINDLESS
    gFiredodoActiveDrawPacketIndex = input.drawPktIdx;
#endif
    const uint debugMeta0 = firedodoGetDebugAlphaMetaFlags();
#ifdef FIREDODO_SM66_BINDLESS
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
#if !defined(FIREDODO_LIT_ZERO_WRITE) && !defined(FIREDODO_PLANAR_MIRROR_OPAQUE)
    if ((uPassModeAndFlags & 0xFFu) != 2u)
    {
        firedodoApplyPassPlanarMirrorClip(input.worldCamRel);
    }
#endif
#ifndef FIREDODO_PLANAR_MIRROR_OPAQUE
    if (debugMeta0 == 0u)
    {
        firedodoApplyBayerDitherClip(input.positionCS.xy, (input.lodDitherBits != 0u) ? input.lodDitherBits : pkt.metaPacked.y);
    }
#endif
    uint matFlags = 0u;
    float unusedCutoff = 0.0f;
    bindlessResolveFlagsAndCutoff(pkt, matFlags, unusedCutoff);
    float2 baseUv = ((matFlags & 2048u) != 0u) ? (input.uv * pkt.texCoordScaleBias.xy) : input.uv;
#else
    uint matFlags = (uint)(uTexCoordScaleBias.w + 0.5f);
    float2 baseUv = ((matFlags & 2048u) != 0u) ? (input.uv * uTexCoordScaleBias.xy) : input.uv;
#endif
    const float2 dBaseUvDx = ddx(baseUv);
    const float2 dBaseUvDy = ddy(baseUv);
    if (debugMeta0 != 0u)
    {
        if ((debugMeta0 & 256u) != 0u)
        {
            return firedodoEncodeUnlitSrgbOverlay(float3(1.0f, 0.02f, 0.02f), 0.38f);
        }
        if ((debugMeta0 & 512u) != 0u)
        {
            const float4 dbgTex = firedodoSampleAlbedoGrad(baseUv, dBaseUvDx, dBaseUvDy);
            const float dbgBaseAlpha = saturate(dbgTex.a * input.color.a * uBaseColorFactor.a);
            return firedodoEncodeUnlitSrgbOverlay(float3(0.02f, 0.20f, 1.0f), max(dbgBaseAlpha, 0.38f));
        }
        const float hlAlpha = (uBaseColorFactor.a > 0.01f) ? saturate(uBaseColorFactor.a) : 0.45f;
        return firedodoEncodeUnlitSrgbOverlay(uBaseColorFactor.rgb, hlAlpha);
    }
#ifdef FIREDODO_ALPHA_PASS_ONLY
    const bool skipSingleTerr = false;
    float4 texColor = firedodoSampleAlbedoGrad(baseUv, dBaseUvDx, dBaseUvDy);
#else
    bool skipSingleTerr = false;
#ifdef FIREDODO_SM66_BINDLESS
    if ((matFlags & 2048u) != 0u && uPunctualAndWaveBCounts.y > 0u)
    {
        const uint regIdx = (pkt.metaPacked.x >> 3u) & 31u;
        if (regIdx < min(uPunctualAndWaveBCounts.y, 32u))
        {
            StructuredBuffer<FiredodoGpuTerrainRegionMaterial> gTerr = ResourceDescriptorHeap[uSrvHeapFrameBase + 8213u];
            skipSingleTerr = (gTerr[regIdx].regionParams.z > 0.5f);
        }
    }
#endif
    float4 texColor = float4(1.0f, 1.0f, 1.0f, 1.0f);
    if (!skipSingleTerr)
    {
        texColor = firedodoSampleAlbedoGrad(baseUv, dBaseUvDx, dBaseUvDy);
        if ((matFlags & 2048u) != 0u)
        {
            float camDistSq = dot(input.worldCamRel, input.worldCamRel);
            if (camDistSq > 196.0f)
            {
                float detileBlend = saturate((sqrt(camDistSq) - 14.0f) * 0.022f) * 0.38f;
                float3 macroRgb = firedodoSampleAlbedoGrad(baseUv * 0.37f + float2(0.17f, 0.43f), dBaseUvDx * 0.37f, dBaseUvDy * 0.37f).rgb;
                texColor.rgb = lerp(texColor.rgb, macroRgb, detileBlend);
            }
        }
    }
#endif
    float3 baseRgb = texColor.rgb * input.color.rgb * uBaseColorFactor.rgb;
#ifdef FIREDODO_SM66_BINDLESS
    const bool isParticleDraw = ((pkt.metaPacked.x & 2048u) != 0u);
    if (!skipSingleTerr)
    {
        firedodoRecordMipFeedback(input.positionCS.xy, dBaseUvDx, dBaseUvDy);
    }
#else
    const bool isParticleDraw = ((matFlags & 8388608u) != 0u);
#endif
    return shadeLitMeshCommon(input, baseUv, baseRgb, texColor.a, 1.0f, matFlags, texColor.rgb, isParticleDraw, true, isFrontFace);
}

float4 PSLitMeshCommonWithGlow(VS3DOut input, bool isFrontFace, bool emitDualSrcGlow, out float outGlowMask)
{
    outGlowMask = 0.0f;
#ifdef FIREDODO_SM66_BINDLESS
    gFiredodoActiveDrawPacketIndex = input.drawPktIdx;
#endif
    const uint debugMeta0 = firedodoGetDebugAlphaMetaFlags();
#ifdef FIREDODO_SM66_BINDLESS
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    if (debugMeta0 == 0u)
    {
        firedodoApplyBayerDitherClip(input.positionCS.xy, (input.lodDitherBits != 0u) ? input.lodDitherBits : pkt.metaPacked.y);
    }
#ifndef FIREDODO_LIT_ZERO_WRITE
    if ((uPassModeAndFlags & 0xFFu) != 2u)
    {
        firedodoApplyPassWaterClip(input.worldCamRel);
        firedodoApplyPassPlanarMirrorClip(input.worldCamRel);
    }
#endif
    uint matFlags = 0u;
    float alphaCutoff = 0.0f;
    bindlessResolveFlagsAndCutoff(pkt, matFlags, alphaCutoff);
#if defined(FIREDODO_ALPHA_PASS_ONLY) || defined(FIREDODO_OPAQUE_MASK_PASS_ONLY)
    float2 baseUv = input.uv;
#else
    float2 baseUv = ((matFlags & 2048u) != 0u) ? (input.uv * pkt.texCoordScaleBias.xy) : input.uv;
#endif
#else
    uint matFlags = (uint)(uTexCoordScaleBias.w + 0.5f);
    float alphaCutoff = uTexCoordScaleBias.z;
    float2 baseUv = ((matFlags & 2048u) != 0u) ? (input.uv * uTexCoordScaleBias.xy) : input.uv;
#endif
    const float2 dBaseUvDx = ddx(baseUv);
    const float2 dBaseUvDy = ddy(baseUv);
    if (debugMeta0 != 0u)
    {
        if ((debugMeta0 & 256u) != 0u)
        {
            return firedodoEncodeUnlitSrgbOverlay(float3(1.0f, 0.02f, 0.02f), 0.38f);
        }
        if ((debugMeta0 & 512u) != 0u)
        {
            const float4 dbgTex = firedodoSampleAlbedoGrad(baseUv, dBaseUvDx, dBaseUvDy);
            const float dbgBaseAlpha = saturate(dbgTex.a * input.color.a * uBaseColorFactor.a);
            return firedodoEncodeUnlitSrgbOverlay(float3(0.02f, 0.20f, 1.0f), max(dbgBaseAlpha, 0.38f));
        }
        const float hlAlpha = (uBaseColorFactor.a > 0.01f) ? saturate(uBaseColorFactor.a) : 0.45f;
        return firedodoEncodeUnlitSrgbOverlay(uBaseColorFactor.rgb, hlAlpha);
    }
#if defined(FIREDODO_ALPHA_PASS_ONLY) || defined(FIREDODO_OPAQUE_MASK_PASS_ONLY)
    const bool skipSingleTerr = false;
    float4 texColor = firedodoSampleAlbedoGrad(baseUv, dBaseUvDx, dBaseUvDy);
#else
    bool skipSingleTerr = false;
#ifdef FIREDODO_SM66_BINDLESS
    if ((matFlags & 2048u) != 0u && uPunctualAndWaveBCounts.y > 0u)
    {
        const uint regIdx = (pkt.metaPacked.x >> 3u) & 31u;
        if (regIdx < min(uPunctualAndWaveBCounts.y, 32u))
        {
            StructuredBuffer<FiredodoGpuTerrainRegionMaterial> gTerr = ResourceDescriptorHeap[uSrvHeapFrameBase + 8213u];
            skipSingleTerr = (gTerr[regIdx].regionParams.z > 0.5f);
        }
    }
#endif
    float4 texColor = float4(1.0f, 1.0f, 1.0f, 1.0f);
    if (!skipSingleTerr)
    {
        texColor = firedodoSampleAlbedoGrad(baseUv, dBaseUvDx, dBaseUvDy);
        if ((matFlags & 2048u) != 0u)
        {
            float camDistSq = dot(input.worldCamRel, input.worldCamRel);
            if (camDistSq > 196.0f)
            {
                float detileBlend = saturate((sqrt(camDistSq) - 14.0f) * 0.022f) * 0.38f;
                float3 macroRgb = firedodoSampleAlbedoGrad(baseUv * 0.37f + float2(0.17f, 0.43f), dBaseUvDx * 0.37f, dBaseUvDy * 0.37f).rgb;
                texColor.rgb = lerp(texColor.rgb, macroRgb, detileBlend);
            }
        }
    }
#endif
    float vertexAndFactorAlpha = input.color.a * uBaseColorFactor.a;
    const bool isPbrAlphaBlend = (matFlags & (32u | 16u)) == (32u | 16u);
    const bool isHashedAlpha = ((matFlags & 16384u) != 0u);
#if defined(FIREDODO_PBR_AUTHORED_MASK) || defined(FIREDODO_SM66_BINDLESS)
    const bool authoredPbrMask = usesAuthoredPbrMask(matFlags);
    const bool alphaMask = alphaCutoff > 0.0f || authoredPbrMask;
    float baseAlpha = (alphaMask || isHashedAlpha || ((matFlags & 16u) != 0u)) ? (texColor.a * vertexAndFactorAlpha) : vertexAndFactorAlpha;
    if (isHashedAlpha)
    {
        const float threshold = firedodoHashedAlphaThreshold(input.worldCamRel, uCameraOriginAndTime.xyz, (uint)uWaveDVisualParams.w);
        clip(baseAlpha - threshold);
    }
    else if (alphaMask)
#else
    float baseAlpha = ((alphaCutoff > 0.0f) || isHashedAlpha || ((matFlags & 16u) != 0u)) ? (texColor.a * vertexAndFactorAlpha) : vertexAndFactorAlpha;
    if (isHashedAlpha)
    {
        const float threshold = firedodoHashedAlphaThreshold(input.worldCamRel, uCameraOriginAndTime.xyz, (uint)uWaveDVisualParams.w);
        clip(baseAlpha - threshold);
    }
    else if (alphaCutoff > 0.0f)
#endif
    {
        const bool isLegacyGlareAlpha = ((matFlags & (32u | 16u)) == 16u) &&
            (((matFlags & 256u) == 0u) || ((matFlags & 512u) != 0u)) &&
            (alphaCutoff < 0.02f) &&
            (((1.0f - uMaterialParams.x) > 0.05f) || (uMaterialParams.y > 0.05f));
        float effCutoff = isLegacyGlareAlpha
            ? 0.0f
            : ((isPbrAlphaBlend && ((matFlags & (128u | 256u | 512u)) == 0u) && alphaCutoff < 0.02f) ? (1.0f / 1024.0f) : alphaCutoff);
        // Paket 9: Never run mip-coverage relaxation on Depth-Only Hair Core (256u) or Pass 6 Fringe (512u):
        // relaxing 0.97f down at grazing cloth folds causes semi-transparent sheer sleeves to write depth
        // and discard overlapping folds behind them. Pass 6 Fringe already renders full [0.004..1.0] alpha.
        if (alphaCutoff >= 0.02f && (matFlags & (256u | 512u)) == 0u)
        {
            effCutoff = firedodoRelaxCutoutCutoffForMip(
                alphaCutoff,
                dBaseUvDx,
                dBaseUvDy,
                firedodoGetAlbedoDimensions(),
                length(input.worldCamRel));
        }
        clip(baseAlpha - effCutoff);
    }
    float3 baseRgb = texColor.rgb * input.color.rgb * uBaseColorFactor.rgb;
#if defined(FIREDODO_ALPHA_PASS_ONLY) || defined(FIREDODO_OPAQUE_MASK_PASS_ONLY)
    const bool isRiggedHairCorePass = false;
#else
    const bool isRiggedHairCorePass = ((matFlags & 256u) != 0u) && ((matFlags & 512u) == 0u);
#endif
    float outAlpha = 1.0f;
#ifndef FIREDODO_OPAQUE_MASK_PASS_ONLY
    if (
#ifdef FIREDODO_SM66_BINDLESS
        ((uPassModeAndFlags & 0xFFu) >= 4u) &&
#endif
        (isRiggedHairCorePass || (matFlags & 16u) != 0u || (
#if defined(FIREDODO_PBR_AUTHORED_MASK) || defined(FIREDODO_SM66_BINDLESS)
            !authoredPbrMask &&
#endif
            alphaCutoff > 0.0f && alphaCutoff < 0.02f)))
    {
        outAlpha = saturate(baseAlpha);
    }
#endif
#if !defined(FIREDODO_ALPHA_PASS_ONLY) && !defined(FIREDODO_OPAQUE_MASK_PASS_ONLY)
#if defined(FIREDODO_SM66_BINDLESS)
    // I16: Pure depth-only stamp (e.g. mirror-glass shore depth) returns immediately with zero lighting or UAV writes.
    if ((uPassModeAndFlags & 1048576u) != 0u)
    {
        return float4(0.0f, 0.0f, 0.0f, 1.0f);
    }
    if ((uPassModeAndFlags & 32768u) != 0u)
    {
        const float bodyDepthAlpha = (!isRiggedHairCorePass && !usesAuthoredPbrMask(matFlags))
            ? min(outAlpha, saturate(baseAlpha))
            : outAlpha;
        // Clear/translucent glass panes standing in water must not overwrite the seabed depth in 8215u
        // with their shallow pane depth; otherwise PSWaterMain skips water absorption & fog on the seabed
        // seen through the submerged glass and produces a bright un-attenuated strip beneath the surface.
        const bool isPreWaterPbr = ((matFlags & 32u) != 0u);
        const bool isTranslucentGlassBody =
            !isRiggedHairCorePass && !usesAuthoredPbrMask(matFlags) &&
            ((matFlags & (16u | 128u | 2048u)) == 16u) &&
            (isPreWaterPbr
                ? (saturate(uMaterialParams.y) < 0.30f && saturate(uMaterialParams.x) < 0.30f)
                : (saturate(uMaterialParams.y) >= 0.22f || saturate(1.0f - uMaterialParams.x) >= 0.52f));
        clip(bodyDepthAlpha - (isTranslucentGlassBody ? 0.75f : 0.50f));
        return float4(0.0f, 0.0f, 0.0f, bodyDepthAlpha);
    }
#elif defined(FIREDODO_PRE_WATER_BODY_DEPTH)
    clip(outAlpha - 0.50f);
    return float4(0.0f, 0.0f, 0.0f, outAlpha);
#endif
    if (isRiggedHairCorePass)
    {
        outGlowMask = 0.0f;
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    }
#endif
#if defined(FIREDODO_SM66_BINDLESS) && !defined(FIREDODO_FUR_SHELL_PASS) && !defined(FIREDODO_OPAQUE_MASK_PASS_ONLY)
    // Skip full lighting (normal map, CSM, 16 multi-probes, 128 punctual lights, uOptDepth atomics)
    // for strictly invisible straight-alpha margin texels that cannot emit glare,
    // mirror reflection, weather droplets, zero-alpha glow, or additive/modulate RGB.
#ifdef FIREDODO_PPLL_GATHER_PASS
    const float kInvisibleMarginCutoff = 0.004f;
#else
    const float kInvisibleMarginCutoff = (1.0f / 512.0f);
#endif
    if (((uPassModeAndFlags & 0xFFu) >= 4u) &&
        ((uPassModeAndFlags & (2097152u | 4194304u)) == 0u) &&
        ((matFlags & (16u | 1024u | 32768u | 0x00400000u)) == 16u) &&
        ((uPunctualAndWaveBCounts.w & 67108864u) == 0u) &&
        (outAlpha < kInvisibleMarginCutoff))
    {
        const bool maybeGlareOrMirror = isPbrAlphaBlend
            ? (uMaterialParams.y >= 0.45f || ((matFlags & 2u) != 0u && uMaterialParams.x < 0.12f))
            : (((1.0f - uMaterialParams.x) > 0.05f) || (uMaterialParams.y > 0.05f));
        if (!maybeGlareOrMirror && uMaterialParams.z <= 1e-4f)
        {
            discard;
        }
    }
#endif
#ifdef FIREDODO_SM66_BINDLESS
    const bool isParticleDraw = ((pkt.metaPacked.x & 2048u) != 0u);
#ifdef FIREDODO_ALPHA_PASS_ONLY
    const bool writeGlowToHdrAlpha = false;
#elif defined(FIREDODO_OPAQUE_MASK_PASS_ONLY)
    const bool writeGlowToHdrAlpha = true;
#else
    const bool writeGlowToHdrAlpha = ((uPassModeAndFlags & 0xFFu) < 4u);
#endif
    firedodoRecordMipFeedback(input.positionCS.xy, dBaseUvDx, dBaseUvDy);
#else
    const bool isParticleDraw = ((matFlags & 8388608u) != 0u);
    const bool writeGlowToHdrAlpha = (alphaCutoff >= 0.02f && (matFlags & 16u) == 0u && !isRiggedHairCorePass);
#endif
    return shadeLitMeshCommonWithGlow(
        input, baseUv, baseRgb, texColor.a, outAlpha, matFlags, texColor.rgb,
        isParticleDraw, writeGlowToHdrAlpha, isFrontFace, emitDualSrcGlow, outGlowMask);
}

#ifdef FIREDODO_LIT_ZERO_WRITE
[earlydepthstencil]
#endif
float4 PSLitMeshMain(VS3DOut input, bool isFrontFace : SV_IsFrontFace) : SV_Target0
{
    float unusedGlow = 0.0f;
    return PSLitMeshCommonWithGlow(input, isFrontFace, false, unusedGlow);
}
)") + std::string(R"(
#ifdef FIREDODO_SM66_BINDLESS
// How far this picture is shifted, in half pictures: the antialiasing draws every picture a part of a pixel to the
// side. The matrix of the pass has that (whatever its name says), the ones of the frame have not.
float2 firedodoWaterPictureShift()
{
    const float3 ahead = uMainViewProj[3].xyz;
    const float2 shift = float2(
        dot(uUnjitteredViewProj[0].xyz - uMainViewProj[0].xyz, ahead),
        dot(uUnjitteredViewProj[1].xyz - uMainViewProj[1].xyz, ahead)) / max(dot(ahead, ahead), 1e-12f);
    return max(abs(shift.x), abs(shift.y)) < 0.01f ? shift : 0.0f;
}
float3 reconstructWaterScenePosCamRel(float2 uv, float rawDepth, float2 pictureShift)
{
    const float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f) - pictureShift;
    const float4 h = mul(uMainInvViewProj, float4(ndc, rawDepth, 1.0f));
    const float invW = (abs(h.w) > 1e-7f) ? (1.0f / h.w) : 1e7f;
    return h.xyz * invW;
}
)") + std::string(firedodo_d3d12_cutover::firedodoGetWaterEdgeHlsl()) + std::string(R"(
#endif

// realWaves: the water has the waves of the weather, so the reflection may be the one that water really has.
float firedodoAboveWaterReflectionWeight(float nDotV, float nativeWeight, bool realWaves)
{
    const uint waterSchlickFresnelFlag = 8192u;
    const float eepFresnelScale = clamp(uEepWaterNormalAndFresnel.z, 0.0f, 1.0f);
    const float eepFresnelOffset = clamp(uEepWaterNormalAndFresnel.w, 0.0f, 1.0f);
    if (realWaves)
    {
        // Water with an IOR of 1.333 mirrors 2 % straight down and everything along the surface. The numbers that the
        // region has for its flat water only nudge that.
        const float seaF0 = clamp(0.0203f + (eepFresnelOffset - 0.50f) * 0.04f, 0.01f, 0.08f);
        const float seaSchlick = seaF0 + (1.0f - seaF0) * pow(1.0f - saturate(nDotV), 5.0f);
        const float mirrored = saturate(seaSchlick * lerp(0.75f, 1.25f, eepFresnelScale));
        return mirrored;
    }
    if ((uPunctualAndWaveBCounts.w & waterSchlickFresnelFlag) == 0u)
    {
        // R80 (A10): Honor EEP fresnelScale and fresnelOffset on the classic water Fresnel path.
        const float eepTerm = saturate(eepFresnelOffset + eepFresnelScale * pow(1.0f - saturate(nDotV), 3.6f));
        return lerp(nativeWeight, eepTerm, 0.75f);
    }
    // 4.13: Realistic Water Reflections (RenderWaterPBRFresnel) uses true physical IOR 1.333 Schlick
    // Fresnel (~2% reflection straight down, rising cleanly to 100% at grazing angles), matching realWaves.
    const float f0 = clamp(0.0203f + (eepFresnelOffset - 0.50f) * 0.04f, 0.01f, 0.08f);
    const float schlick = f0 + (1.0f - f0) * pow(1.0f - saturate(nDotV), 5.0f);
    return saturate(schlick * lerp(0.75f, 1.25f, eepFresnelScale));
}

// The sea of the weather (firedodo_weather_sea_state.h), as the ocean pass has written it for this picture. Without
// it the water is flat and only carries the normal maps of the region's own water.
bool firedodoSeaIsUp()
{
#ifdef FIREDODO_SM66_BINDLESS
    return ((uWeatherWaterAndWaveParams.x > 1e-3f) || ((uint(uWeatherWindAndFrontParams.w + 0.5f) & 8u) != 0u)) &&
           (uWaterGlintAndFftParams.z > 0.5f);
#else
    return false;
#endif
}

#ifdef FIREDODO_SM66_BINDLESS
// The same piece of resting water in the three wave tiles, which are 184, 47 and 11 m wide
void firedodoSeaTiles(float2 rest, out float2 uv0, out float2 uv1, out float2 uv2)
{
    const uint packedX = uint(uWaterRegionWaveUvOffset.z + 0.5f);
    const uint packedY = uint(uWaterRegionWaveUvOffset.w + 0.5f);
    uv0 = rest * (1.0f / 184.0f) + uWaterRegionWaveUvOffset.xy;
    uv1 = (rest + float2(float(packedX & 63u), float(packedY & 63u))) * (1.0f / 47.0f);
    uv2 = (rest + float2(float((packedX >> 6u) & 15u), float((packedY >> 6u) & 15u))) * (1.0f / 11.0f);
}

// How high the land is (m), far down where nobody knows
float firedodoSeaLand(float2 worldXY)
{
    Texture2DArray<float> land = ResourceDescriptorHeap[uSrvHeapFrameBase + 8255u];
    SamplerState landSamp = SamplerDescriptorHeap[firedodoSamplerBankBase() + 8u];
    return firedodoOceanLand(land, landSamp, worldXY, uWaterTerrainHeightParams.xyz, uWaterFarLand.xyz);
}

// How much a beach that is made of things rises to the east and to the north for each metre
float2 firedodoSeaLandRises(float2 worldXY)
{
    Texture2DArray<float> land = ResourceDescriptorHeap[uSrvHeapFrameBase + 8255u];
    SamplerState landSamp = SamplerDescriptorHeap[firedodoSamplerBankBase() + 8u];
    return firedodoOceanLandRises(land, landSamp, worldXY, uWaterTerrainHeightParams.xyz);
}

// What the depth leaves of the waves: 0 on the beach, 1 out at sea and where the land is not known
float firedodoSeaDepthFade(float2 rest, float waterWorldZ)
{
    return firedodoOceanDepthFade(waterWorldZ - firedodoSeaLand(rest), uWaterSeaShape.x);
}

// .x = 3D wake wave height (m), .yz = slope (dh/dx, dh/dy) from the 160 m near slice of SRV 8193u.
float3 firedodoSampleWakeWave(float2 rest, bool wantSlope)
{
    if ((uint(uWeatherWindAndFrontParams.w + 0.5f) & 8u) == 0u)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float2 nearAt = rest - uWaterFoamMiddle.xy;
    const float edgeFade = 1.0f - smoothstep(60.0f, 78.0f, max(abs(nearAt.x), abs(nearAt.y)));
    if (edgeFade <= 1e-4f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    Texture2DArray<float4> foamMaps = ResourceDescriptorHeap[uSrvHeapFrameBase + 8193u];
    SamplerState mapSamp = SamplerDescriptorHeap[firedodoSamplerBankBase() + 13u];
    const float2 uv = nearAt * (1.0f / 160.0f) + 0.5f;
    const float hC = foamMaps.SampleLevel(mapSamp, float3(uv, 0.0f), 0.0f).b * edgeFade;
    if (!wantSlope)
    {
        return float3(hC, 0.0f, 0.0f);
    }
    const float dUv = 1.0f / 512.0f;
    const float hL = foamMaps.SampleLevel(mapSamp, float3(uv - float2(dUv, 0.0f), 0.0f), 0.0f).b;
    const float hR = foamMaps.SampleLevel(mapSamp, float3(uv + float2(dUv, 0.0f), 0.0f), 0.0f).b;
    const float hD = foamMaps.SampleLevel(mapSamp, float3(uv - float2(0.0f, dUv), 0.0f), 0.0f).b;
    const float hU = foamMaps.SampleLevel(mapSamp, float3(uv + float2(0.0f, dUv), 0.0f), 0.0f).b;
    const float invTwoDx = 1.0f / 0.625f;
    return float3(hC, (hR - hL) * (invTwoDx * edgeFade), (hU - hD) * (invTwoDx * edgeFade));
}
#endif

// The surface that the waves move is three grids inside each other (kSeaGridLevels in firedodo_d3d12_water_grid.h):
// x = metres between the corners, y = half the width (m). They are there when uWaterDenseGridParams.z is not 0.
static const float2 kFiredodoSeaGrid[3] = { float2(1.0f, 80.0f), float2(2.0f, 160.0f), float2(4.0f, 512.0f) };

// Each grid follows the camera in hops of two of its squares, so its corners stay where they are on the water.
float2 firedodoSeaGridMiddle(uint level)
{
    const float hop = 2.0f * kFiredodoSeaGrid[level].x;
    return floor(uWaterDenseGridParams.xy / hop) * hop;
}

// Slope variance of the waves that are too small to be seen in a pixel that covers this many metres
// (SeaSpectrum::hiddenSlope, whose steps are kSeaHiddenFirstM * 3^i)
float firedodoSeaHiddenSlope(float footprint)
{
    const float at = log2(max(footprint, 1e-4f) * 25.0f) * 0.6309298f;
    const float inTable = clamp(at, 0.0f, 6.999f);
    const uint i = uint(inTable);
    const float smaller = uWaterHiddenSlope[i >> 2u][i & 3u];
    const float larger = uWaterHiddenSlope[(i + 1u) >> 2u][(i + 1u) & 3u];
    return lerp(smaller, larger, inTable - float(i)) * exp2(min(at, 0.0f) * 3.1699250f);
}

// On rough water the eye sees the sides of the small waves that are turned to it, and the more so the lower it looks.
// cosView: between the normal and the eye, sigma: spread of the slope along the view. Returns how far the normal of
// what is seen leans towards the eye. It is the mean over a normal spread, each slope counted for how much of it is
// seen, within 2 %.
float firedodoSeaLeanToEye(float cosView, float sigma)
{
    const float v = cosView / (sqrt(saturate(1.0f - cosView * cosView)) * sigma + 1e-4f);
    const float c = 1.0f + 1.0f / (1.0f + exp(0.78f * v - 0.28f));
    return 0.5f * sigma * (sqrt(v * v + 4.0f * c) - v);
}

// What is left of light that has gone this many metres through the water. Water takes the red first, so a sand bank is
// turquoise and the deep is blue. The colour that the region has given its water gets through best: red water stays red.
// With the blue that Second Life starts with, these are the numbers of a clear sea: 0.28, 0.07 and 0.01 per metre.
float3 firedodoSeaLightLeft(float3 waterColourLin, float metres)
{
    const float3 code = pow(max(waterColourLin, 1e-6f), 1.0f / 2.2f);
    const float3 share = code / max(code.r, max(code.g, code.b));
    const float3 taken = 0.38f * pow(max(1.0f - share, 0.0f), 1.8f) + 0.010f;
    return exp(-taken * max(metres, 0.0f));
}

// The light outdoors on a white surface, worked out like the light on the ordinary surfaces of the region (see
// useCoherentA4Pbr in shadeLitMeshCommonWithGlow), so that foam is as white as a white thing beside it.
struct FiredodoWhiteLight
{
    float3 plain;       // light from the sky as the region has set it
    float3 sky;         // the same from the sky dome, and from the probes once they have been asked
    float3 sun;         // light of the sun or the moon on a surface that is turned to it
    float3 sunDir;
    bool classicMode;   // a region from before PBR
};

FiredodoWhiteLight firedodoOutdoorWhiteLight(float3 N)
{
    const float skyHdrScale = max(abs(uEepSunColorAndIntensity.w), 0.05f);
    const float3 skyHorLin = firedodoSrgbToLinearRgb(clamp(uEepSkyHorizonAndHaze.xyz, 0.0f, 5.0f)) * skyHdrScale;
    FiredodoWhiteLight w;
    if (uPbrSelectedLightAndClassicMode.w < 0.0f || uPbrScalesAndDensity.w <= 0.5f ||
        (uPbrScalesAndDensity.x + uPbrScalesAndDensity.y) <= 0.01f)
    {
        w.sunDir = uSunDirAndIntensity.xyz;
        w.sun = firedodoSrgbToLinearRgb(clamp(uEepSunColorAndIntensity.xyz, 0.0f, 2.5f)) * skyHdrScale;
        w.plain = firedodoSrgbToLinearRgb(clamp(uEepAmbientColorAndProbeAmb.xyz, 0.0f, 2.5f)) * skyHdrScale * 0.3f + skyHorLin * 0.4f;
        w.sky = w.plain;
        w.classicMode = false;
        return w;
    }
    const float3 worldLight = uPbrSelectedWorldLightAndLightnormY.xyz;
    w.sunDir = (dot(worldLight, worldLight) > 1e-12f) ? normalize(worldLight) : uSunDirAndIntensity.xyz;
    w.classicMode = (uPbrSelectedLightAndClassicMode.w > 0.5f);
    const float3 sunlight = uPbrSelectedLightAndClassicMode.xyz;
    const float3 ambient = uPbrAmbientAndCloudShadow.xyz;
    const float cloudShadow = saturate(uPbrAmbientAndCloudShadow.w);
    const float3 blueDensity = uPbrBlueDensityAndHazeDensity.xyz;
    const float hazeDensity = uPbrBlueDensityAndHazeDensity.w;
    const float airAbove = uPbrScalesAndDensity.z * max(uPbrScalesAndDensity.w, 1.0f);
    const float lightnormY = uPbrSelectedWorldLightAndLightnormY.w;
    const float3 lightAtten = (blueDensity + hazeDensity * 0.25f) * airAbove;
    const float aside = min(abs(dot(N, w.sunDir)), 1.0f) * 0.5f;
    float3 amblit = pow(max(ambient + (1.0f - ambient) * (cloudShadow * 0.5f), 0.0f), 0.9f) * (0.57f * (1.0f - aside * aside));
    float3 sunlit = sunlight * exp(-lightAtten * (1.0f / max(1e-6f, lightnormY)));
    if (!w.classicMode)
    {
        amblit = dot(firedodoSrgbToLinearRgb(amblit), float3(0.2126f, 0.7152f, 0.0722f)).xxx;
        sunlit = firedodoSrgbToLinearRgb(sunlit);
    }
    w.sun = sunlit * (uPbrScalesAndDensity.x * (w.classicMode ? 1.35f : 1.0f));
    w.plain = amblit * uPbrScalesAndDensity.y;
    w.sky = w.plain;
    const float probeAmb = max(0.0f, uReflectionProbeParams.w);
    if (!w.classicMode && probeAmb > 0.0f && uPbrScalesAndDensity.z > 0.0f)
    {
        const float blueMid = max(0.5f * (min(blueDensity.r, min(blueDensity.g, blueDensity.b)) +
                                          max(blueDensity.r, max(blueDensity.g, blueDensity.b))), 0.0f);
        const float blueHorizon = clamp(blueMid * 1.12f, 0.0f, 1.5f);
        const float dense = max(blueMid + abs(hazeDensity), 1e-5f);
        const float blueShare = blueMid / dense;
        const float hazeShare = abs(hazeDensity) / dense;
        const float3 sunSky = max(sunlight, 0.0f) * exp(-lightAtten * (1.0f / max(1e-4f, 0.42f + max(0.0f, lightnormY))));
        const float sunSkyMid = 0.5f * (min(sunSky.r, min(sunSky.g, sunSky.b)) + max(sunSky.r, max(sunSky.g, sunSky.b)));
        const float3 bounce = max(ambient, 0.0f) * 0.35f;
        const float bounceMid = 0.5f * (min(bounce.r, min(bounce.g, bounce.b)) + max(bounce.r, max(bounce.g, bounce.b)));
        const float through = exp(-clamp(dense * (airAbove / 0.42f), 0.0f, 12.0f));
        const float glow = (uEepSunColorAndIntensity.w > 0.05f) ? 0.72f : 0.0f;
        const float above = (blueHorizon * blueShare * (sunSkyMid + bounceMid) +
                             0.19f * hazeShare * (sunSkyMid * glow + bounceMid)) * (1.0f - through);
        const float sunBelow = sunSkyMid * (1.0f - cloudShadow);
        const float bounceBelow = bounceMid + max(0.0f, 1.0f - bounceMid) * (cloudShadow * 0.5f);
        const float below = blueHorizon * blueShare * (sunBelow + bounceBelow) +
                            0.19f * hazeShare * (sunBelow * glow + bounceBelow);
        const float dome = firedodoSrgbToLinearChannel(
            clamp(lerp(above, below, 1.0f - sqrt(sqrt(through))) * 2.0f, 0.0f, 5.0f)) * skyHdrScale;
        const float3 skyZenLin = firedodoSrgbToLinearRgb(clamp(uEepSkyZenithAndMoon.xyz, 0.0f, 5.0f)) * skyHdrScale;
        const float3 skyMean = lerp(skyHorLin, skyZenLin, 0.45f);
        const float skyMeanLuma = dot(skyMean, float3(0.2126f, 0.7152f, 0.0722f));
        const float3 fromSky = (skyMeanLuma > 1e-4f) ? lerp(dome.xxx, skyMean * (dome / skyMeanLuma), 0.45f) : dome.xxx;
        const float3 fromGround = w.sun * 0.16f + fromSky * 0.22f;
        const float3 domeIrr = lerp(fromGround, fromSky, 0.35f + 0.65f * saturate(N.z * 0.5f + 0.5f));
        w.sky = lerp(w.plain, domeIrr * probeAmb, min(probeAmb, 1.0f));
    }
    return w;
}

// The colour of a dull white surface in that light. NdotL and shadowVis: how the sun reaches it.
float3 firedodoWhiteSurface(FiredodoWhiteLight w, float NdotL, float shadowVis)
{
    if (w.classicMode)
    {
        const float3 fromSky = firedodoLinearToSrgbRgb(firedodoSrgbToLinearRgb(max(w.sky, 0.0f) * 0.9f));
        const float3 fromSun = firedodoLinearToSrgbRgb(min(pow(NdotL, 1.2f), shadowVis).xxx) * w.sun * 0.7f;
        return firedodoSrgbToLinearRgb(fromSky + fromSun) * 1.1f;
    }
    return max(w.sky, 0.0f) + w.sun * (NdotL * shadowVis);
}

// Animated cellular raindrop ripple rings on exposed region water surfaces during rain.
float2 firedodoEvalWaterRainRipples(float2 worldXY, float t, float rainIntensity, float dist)
{
    if (rainIntensity <= 0.01f || dist >= 42.0f)
    {
        return float2(0.0f, 0.0f);
    }
    const float distFade = (1.0f - smoothstep(22.0f, 42.0f, dist)) * saturate(rainIntensity);
    float2 rippleSlope = float2(0.0f, 0.0f);
    [unroll]
    for (int layer = 0; layer < 2; ++layer)
    {
        const float scale = (layer == 0) ? 1.45f : 2.35f;
        const float speed = (layer == 0) ? 1.35f : 1.75f;
        const float2 p = worldXY * scale + float2(float(layer) * 13.7f, float(layer) * 29.3f);
        const float2 cell = floor(p);
        const float2 f = frac(p);
        const float h0 = frac(sin(dot(cell, float2(127.1f, 311.7f))) * 43758.5453f);
        const float h1 = frac(sin(dot(cell, float2(269.5f, 183.3f))) * 43758.5453f);
        const float h2 = frac(sin(dot(cell, float2(419.2f, 371.9f))) * 43758.5453f);
        const float life = frac(t * speed + h2);
        const float2 center = 0.30f + 0.40f * float2(h0, h1);
        const float2 d = f - center;
        const float r = length(d);
        const float ringRadius = life * 0.27f;
        const float ringDist = r - ringRadius;
        const float envelope = exp(-ringDist * ringDist * 180.0f) * (1.0f - life) * smoothstep(0.0f, 0.12f, life);
        const float wave = sin(ringDist * 42.0f) * envelope;
        const float2 dir = (r > 1e-4f) ? (d / r) : float2(0.0f, 0.0f);
        rippleSlope += dir * (wave * 0.22f);
    }
    return rippleSlope * distFade;
}
)") + std::string(R"(
// Physically based GGX dual-lobe Sun & Moon Water Glitter Path (IOR 1.333, F0 = 0.02, Specular AA)
float firedodoWaterGgxD(float NdotH, float alpha)
{
    const float a2 = alpha * alpha;
    const float d = (NdotH * NdotH) * (a2 - 1.0f) + 1.0f;
    return a2 / max(3.14159265f * d * d, 1e-6f);
}

float firedodoWaterSmithG1(float NdotX, float alpha)
{
    const float a2 = alpha * alpha;
    return (2.0f * NdotX) / max(NdotX + sqrt(a2 + (1.0f - a2) * NdotX * NdotX), 1e-5f);
}

float3 firedodoEvalSingleCelestialGlintLinear(
    float3 N,
    float3 V,
    float3 lightDir,
    float3 lightColorLin,
    float shadowVis,
    float specAaVar,
    float dist,
    float hiddenSlope,  // slope variance of the waves that are smaller than the pixel, < 0 = nobody knows
    float intensityScale,
    bool isMoonProfile)
{
    if (intensityScale <= 1e-4f || shadowVis <= 1e-4f || lightDir.z <= 0.001f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float horizonFade = smoothstep(0.002f, 0.065f, lightDir.z);
    const float NdotL = saturate(dot(N, lightDir));
    const float NdotV = saturate(abs(dot(N, V)));
    if (NdotL <= 1e-4f || NdotV <= 1e-4f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float3 H = normalize(lightDir + V);
    const float NdotH = saturate(dot(N, H));
    const float VdotH = saturate(dot(V, H));
    if (NdotH <= 0.35f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }

    // Dielectric water Schlick Fresnel (IOR 1.333 -> F0 = 0.02): calm overhead, dramatic glitter path at grazing angles
    const float fresnel = 0.02f + 0.98f * pow(1.0f - VdotH, 5.0f);

    // Screen-space normal-derivative Specular AA, and the waves that are too small for the pixel: on flat water a guess
    // from the distance, on a sea what they really are (DLSS/SMAA shimmer-free)
    const float distRough = (hiddenSlope < 0.0f) ? smoothstep(10.0f, 240.0f, dist) * 0.135f : 0.0f;
    const float hidden = max(hiddenSlope, 0.0f);
    const float moonSoft = isMoonProfile ? 1.28f : 1.0f;
    // On the sea the slopes are known, and the sun glitters as much as it does in water: one lobe as wide as the slopes.
    const bool realSlopes = (hiddenSlope >= 0.0f) && !isMoonProfile;
    const float alphaSharp = realSlopes
        ? clamp(sqrt(0.0020f + specAaVar * 0.42f + hidden), 0.045f, 0.60f)
        : clamp((sqrt(0.0020f + specAaVar * 0.42f + hidden * 0.55f) + distRough * 0.35f) * moonSoft, 0.036f, 0.30f);
    const float alphaBroad = clamp((sqrt(0.0220f + specAaVar * 0.62f + hidden * 1.35f) + distRough * 0.85f) * moonSoft, 0.120f, 0.52f);

    const float D_sharp = firedodoWaterGgxD(NdotH, alphaSharp);
    const float G_sharp = firedodoWaterSmithG1(NdotV, alphaSharp) * firedodoWaterSmithG1(NdotL, alphaSharp);
    const float specSharp = (D_sharp * G_sharp) / max(4.0f * NdotV * NdotL, 0.04f);

    const float D_broad = firedodoWaterGgxD(NdotH, alphaBroad);
    const float G_broad = firedodoWaterSmithG1(NdotV, alphaBroad) * firedodoWaterSmithG1(NdotL, alphaBroad);
    const float specBroad = (D_broad * G_broad) / max(4.0f * NdotV * NdotL, 0.06f);

    // Balance crisp individual wave-facet sparkles (sharp lobe) with cohesive glitter path (broad lobe)
    // (1.428 * the 2.20 in the light of the sun = pi: here a white surface has the brightness 1 in full sun, not 1 / pi)
    const float sharpGain = isMoonProfile ? 0.16f : (realSlopes ? 1.428f : 0.34f);
    const float broadGain = isMoonProfile ? 0.52f : (realSlopes ? 0.0f : 0.44f);
    const float rawSpec = (specSharp * sharpGain + specBroad * broadGain) * fresnel * NdotL * shadowVis * horizonFade * intensityScale;

    // Soft HDR knee keeps direct facets bright enough to softly kiss bloom without unnatural neon blowout
    const float maxPeak = isMoonProfile ? 2.15f : 7.50f;
    const float3 rawLin = lightColorLin * rawSpec;
    return rawLin / (1.0f + rawLin / maxPeak);
}
)") + std::string(R"(
float4 PSWaterMain(VS3DOut input) : SV_Target0
{
#ifdef FIREDODO_SM66_BINDLESS
    gFiredodoActiveDrawPacketIndex = input.drawPktIdx;
    firedodoApplyPassPlanarMirrorClip(input.worldCamRel);
#endif
    float t = uCameraOriginAndTime.w;
    float2 worldXY = input.worldCamRel.xy + uCameraOriginAndTime.xy;
#ifdef FIREDODO_SM66_BINDLESS
    // Where this piece of water lies when nothing moves it: patterns stay on the waves instead of sliding over them.
    const bool onSeaGrid = (input.color.b > 0.5f);
    const float2 restWorldXY = onSeaGrid ? input.uv : worldXY;
    // The flat water and each grid leave out what the next finer grid covers, so that nothing is drawn twice.
    const uint gridsInside = (uWaterDenseGridParams.z > 4.0f) ? (onSeaGrid ? uint(input.color.r + 0.5f) : 3u) : 0u;
    if (gridsInside > 0u)
    {
        const float2 fromMiddle = abs(restWorldXY - firedodoSeaGridMiddle(gridsInside - 1u));
        const float leftOut = kFiredodoSeaGrid[gridsInside - 1u].y - (onSeaGrid ? 0.005f : 0.04f);
        if (max(fromMiddle.x, fromMiddle.y) < leftOut)
        {
            discard;
        }
    }
#else
    // Without bindless nothing moves the water: the flat water is whole, and the grids that would move are left out.
    const float2 restWorldXY = worldXY;
    if (uMaterialParams.x > 0.5f)
    {
        discard;
    }
#endif
    // R80 (A10): Drive water wave scroll directions and normal scale from EEP LLSettingsWater.
    // With the waves of the weather they follow the clock of those, which stands still when a photo is set up.
    const float activeWaveT = (uWeatherWaterAndWaveParams.x > 1e-3f) ? uWaterSeaLook.x : t;
    const bool seaIsUp = firedodoSeaIsUp();
    const float2 w1Dir = clamp(uEepWaterWaveDirs.xy, -20.0f, 20.0f);
    const float2 w2Dir = clamp(uEepWaterWaveDirs.zw, -20.0f, 20.0f);
    const float3 nScale = max(float3(uEepWaterNormalAndFresnel.xy, uEepWaterRefractAndBlur.x), float3(0.05f, 0.05f, 0.05f));
    const float2 restDx = ddx(restWorldXY);
    const float2 restDy = ddy(restWorldXY);
    const float2 uvScale0 = 0.090f / nScale.xy;
    const float2 uvScale1 = 0.190f / float2(nScale.y, nScale.z);
    const float2 uvScale2 = 0.420f / nScale.xz;
    float2 waveUv0 = restWorldXY * uvScale0 + w1Dir * (activeWaveT * 0.028f);
    float2 waveUv1 = restWorldXY * uvScale1 + w2Dir * (activeWaveT * 0.024f);
    float2 waveUv2 = restWorldXY * uvScale2 + (w1Dir - w2Dir) * (activeWaveT * 0.018f);
    const float2 dWaveUv0Dx = ddx(waveUv0);
    const float2 dWaveUv0Dy = ddy(waveUv0);
    const float2 dWaveUv1Dx = ddx(waveUv1);
    const float2 dWaveUv1Dy = ddy(waveUv1);
    const float2 dWaveUv2Dx = ddx(waveUv2);
    const float2 dWaveUv2Dy = ddy(waveUv2);

#ifdef FIREDODO_SM66_BINDLESS
    // Skip main-camera screen-space water exclusion mask during planar mirror captures
    // (uPassModeAndFlags bit 262144) because exclMaskTex is rasterized from the main camera.
    if ((uPunctualAndWaveBCounts.w & 4u) != 0u && (uPassModeAndFlags & 262144u) == 0u)
    {
        Texture2D<float> exclMaskTex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8216u];
        uint exclW = 0u, exclH = 0u;
        exclMaskTex.GetDimensions(exclW, exclH);
        if (exclW > 0u && exclH > 0u)
        {
            const float2 vpExcl = (uViewportAndNearZ.x > 1.0f && uViewportAndNearZ.y > 1.0f)
                ? uViewportAndNearZ.xy
                : float2(exclW, exclH);
            const float2 exclUv = saturate(input.positionCS.xy / vpExcl);
            const int2 exclPx = clamp(int2(exclUv * float2(exclW, exclH)), int2(0, 0), int2(int(exclW) - 1, int(exclH) - 1));
            if (exclMaskTex.Load(int3(exclPx, 0)) > 0.5f)
            {
                discard;
            }
        }
    }
#endif

    float distSq = dot(input.worldCamRel, input.worldCamRel);
    float2 n0 = firedodoSampleAlbedoGrad(waveUv0, dWaveUv0Dx, dWaveUv0Dy).rg * 2.0f - 1.0f;
    float2 n1 = firedodoSampleAlbedoGrad(waveUv1, dWaveUv1Dx, dWaveUv1Dy).rg * 2.0f - 1.0f;
    float2 n2 = firedodoSampleAlbedoGrad(waveUv2, dWaveUv2Dx, dWaveUv2Dy).rg * 2.0f - 1.0f;
#ifdef FIREDODO_SM66_BINDLESS
    uint matFlags = 0u;
    float unusedWaterCutoff = 0.0f;
    bindlessResolveFlagsAndCutoff(gDrawPackets[gFiredodoActiveDrawPacketIndex], matFlags, unusedWaterCutoff);
#else
    uint matFlags = (uint)(uTexCoordScaleBias.w + 0.5f);
#endif
    if ((matFlags & 1u) != 0u && distSq < 160000.0f)
    {
        float2 nm0 = firedodoSampleNormalWrap(waveUv0, dWaveUv0Dx, dWaveUv0Dy).rg * 2.0f - 1.0f;
        float2 nm1 = firedodoSampleNormalWrap(waveUv1, dWaveUv1Dx, dWaveUv1Dy).rg * 2.0f - 1.0f;
        n0 = lerp(n0, nm0, 0.65f);
        n1 = lerp(n1, nm1, 0.65f);
    }
)") + std::string(R"(
    float invDist = rsqrt(max(distSq, 1e-8f));
    float dist = distSq * invDist;
    float3 V = -input.worldCamRel * invDist;
    float waveFade = saturate(1.0f - dist * 0.0012f);
    float2 rippleXY = (n0 * 0.45f + n1 * 0.35f + n2 * 0.20f) * (0.30f + 0.48f * waveFade);
    const float regionWaterZ = firedodoResolveWaterHeightAtWorldXY(worldXY);

    // The sea of the weather. The waves of all three tiles are added up before they are made into a surface.
    float3 seaN = float3(0.0f, 0.0f, 1.0f); // normal of the moved surface, not of length 1
    float seaLeft = 0.0f;                   // what the depth leaves of the waves
    float seaZ = 0.0f;                      // how far the wave lifts the water here (m)
    float seaCrest = 0.0f;                  // how much harder than usual the water is drawn together, in standard deviations
    float seaPrint = 0.0f;                  // how far the pixel reaches over the foam (m)
    float hiddenSlope = -1.0f;              // slope variance of the waves that are smaller than the pixel
#ifdef FIREDODO_SM66_BINDLESS
    if (seaIsUp)
    {
        const float across = abs(restDx.x * restDy.y - restDx.y * restDy.x);
        const float spread = dot(restDx, restDx) + dot(restDy, restDy);
        const float longer = sqrt(max(0.5f * (spread + sqrt(max(spread * spread - 4.0f * across * across, 0.0f))), 1e-12f));
        const float shorter = across / longer;
        seaPrint = sqrt(longer * max(shorter, min(longer, 0.3f)));
        if (uWeatherWaterAndWaveParams.x > 1e-3f)
        {
            Texture2DArray<float4> waves = ResourceDescriptorHeap[uSrvHeapFrameBase + 8192u];
            SamplerState waveSamp = SamplerDescriptorHeap[firedodoSamplerBankBase() + 9u];
            float2 uv0, uv1, uv2;
            firedodoSeaTiles(restWorldXY, uv0, uv1, uv2);
            const float4 a0 = waves.Sample(waveSamp, float3(uv0, 0.0f));
            const float4 a1 = waves.Sample(waveSamp, float3(uv1, 1.0f));
            const float4 a2 = waves.Sample(waveSamp, float3(uv2, 2.0f));
            const float4 b0 = waves.Sample(waveSamp, float3(uv0, 3.0f));
            const float4 b1 = waves.Sample(waveSamp, float3(uv1, 4.0f));
            const float4 b2 = waves.Sample(waveSamp, float3(uv2, 5.0f));
            FiredodoOceanPoint p;
            p.move = a0.xyz + a1.xyz + a2.xyz;
            p.slope = b0.xy + b1.xy + b2.xy;
            p.pull = float3(a0.w + a1.w + a2.w, b0.z + b1.z + b2.z, b0.w + b1.w + b2.w);

            seaLeft = firedodoSeaDepthFade(restWorldXY, regionWaterZ);
            const float2 seaDir = uWaterSeaDirAndFoamShift.xy;
            seaN = lerp(seaN, firedodoOceanNormal(p, uWaterSeaShape.xyz, seaDir), seaLeft);
            seaN.z = max(seaN.z, 0.12f);
            seaZ = firedodoOceanMove(p.move, uWaterSeaShape.xyz, seaDir).z * seaLeft;
            seaCrest = (1.0f - firedodoOceanFold(float3(a0.w, b0.z, b0.w))) / max(uWaterSeaShape.w, 1e-3f);
            hiddenSlope = firedodoSeaHiddenSlope(max(shorter, 0.5f * longer)) * seaLeft * seaLeft;
            // The normal maps of the region stay as fine ripples between the waves.
            rippleXY *= 0.28f;
        }
        const float3 wakeWave = firedodoSampleWakeWave(restWorldXY, true);
        if (abs(wakeWave.x) > 1e-4f || dot(wakeWave.yz, wakeWave.yz) > 1e-6f)
        {
            seaN.xy -= wakeWave.yz * seaN.z;
            seaZ += wakeWave.x;
        }
    }
#endif
    rippleXY += firedodoEvalWaterRainRipples(
        restWorldXY,
        uWeatherWaterAndWaveParams.w,
        uWeatherWaterAndWaveParams.z,
        dist);
    const float waterSurfCamRelZ = regionWaterZ - uCameraOriginAndTime.z;
    const bool camInDryExcl = isCameraInWaterExclusion();
    float3 waterFogLin = float3(0.0f, 0.0f, 0.0f);
    float kdUw = 0.0f, kdAbove = 0.0f, waterKs = 0.0f, waterE0 = 0.0f;
    bool rawCamUw = false;
    firedodoResolveStockWaterFogParams(waterFogLin, kdUw, kdAbove, waterKs, waterE0, rawCamUw);
    bool isUnderwaterView = !camInDryExcl && rawCamUw && (uCameraOriginAndTime.z < regionWaterZ + 0.05f);
    float3 N = isUnderwaterView
        ? normalize(float3(rippleXY - seaN.xy, -seaN.z))
        : normalize(float3(rippleXY + seaN.xy, seaN.z));
    const float3 waveN = N;
    if (seaIsUp && !isUnderwaterView)
    {
        // What is mirrored comes from the sides of the small waves that the eye can see.
        const float cosView = dot(N, V);
        const float3 toEye = V - N * cosView;
        const float lean = firedodoSeaLeanToEye(cosView, sqrt(0.5f * hiddenSlope + 0.0016f));
        N = normalize(N + toEye * (lean * rsqrt(max(dot(toEye, toEye), 1e-6f))));
    }
    else if (!isUnderwaterView)
    {
        // Keep wave micro-normals front-facing at grazing camera angles so wave back-slopes never
        // spike Schlick Fresnel to 0.95 or fold reflections downward into brown seabed probe undersides.
        const float minNdotV = max(0.06f, saturate(V.z) * 0.55f);
        const float rawNdotV = dot(N, V);
        if (rawNdotV < minNdotV)
        {
            N = normalize(N + V * ((minNdotV - rawNdotV) * 1.15f));
        }
    }
    // The sun glitters in the waves themselves. seaBlur: how much the small waves blur what the water mirrors.
    const float3 glintN = seaIsUp ? waveN : N;
    const float seaBlur = seaIsUp ? sqrt(sqrt(hiddenSlope + 0.003f)) : 0.0f;

    float3 L = uSunDirAndIntensity.xyz;
    float NdotV = saturate(abs(dot(N, V)));
    const float rayDirZ = input.worldCamRel.z * invDist;

    float3 waterFogColor = firedodoLinearToSrgbRgb(waterFogLin);
    float waterSkyHdrScale = max(abs(uEepSunColorAndIntensity.w), 0.05f);

    float3 R = reflect(-V, N);
    const float3 Rrefl = (!isUnderwaterView && R.z < 0.025f)
        ? normalize(float3(R.x, R.y, 0.025f))
        : R;
    float reflZenith = saturate(abs(Rrefl.z) * 0.85f + 0.15f);
    float3 sunRgb = uEepSunColorAndIntensity.xyz * 2.45f;
    float3 skyHorizon = uEepSkyHorizonAndHaze.xyz;
    float3 skyZenith = uEepSkyZenithAndMoon.xyz;
    float3 skyRefl = lerp(skyHorizon, skyZenith, reflZenith);
    float cloudCov = saturate(uEepCloudColorAndDensity.w);
    float3 lightningWaterReflLin = float3(0.0f, 0.0f, 0.0f);
#ifdef FIREDODO_SM66_BINDLESS
    if (((uPunctualAndWaveBCounts.w & 134217728u) != 0u) && (uWeatherCloudMapParams.z > 1e-6f) && (uWeatherCloudMapParams.w > 0.02f) && abs(Rrefl.z) > 0.02f)
    {
        // Phase 4: Sample the unified world-space 2D Cloud Map (SRV 8253u) along reflected ray Rrefl
        // so water reflections match volumetric 3D clouds overhead without blowing out Enhanced EEP water.
        Texture2D<float> weatherCloudMap = ResourceDescriptorHeap[uSrvHeapFrameBase + 8253u];
        SamplerState wrapSamp = SamplerDescriptorHeap[firedodoSamplerBankBase() + 0u];
        const float reflCloudAlt = max(185.0f, uCameraOriginAndTime.z + 95.0f);
        const float reflDist = clamp((reflCloudAlt - (input.worldCamRel.z + uCameraOriginAndTime.z)) / max(abs(Rrefl.z), 0.08f), 0.0f, 3200.0f);
        const float2 reflWorldXY = worldXY + Rrefl.xy * reflDist;
        const float2 cmUv = (reflWorldXY - uWeatherCloudMapParams.xy) * uWeatherCloudMapParams.z + 0.5f;
        const float mapCov = saturate(weatherCloudMap.SampleLevel(wrapSamp, cmUv, 0.0f));
        const uint weatherModeFlags = uint(uWeatherWindAndFrontParams.w + 0.5f);
        const bool isPersonalWeatherWater = ((weatherModeFlags & 1u) != 0u);
        const float elevFade = isPersonalWeatherWater
            ? smoothstep(0.04f, 0.28f, abs(Rrefl.z))
            : smoothstep(0.09f, 0.38f, abs(Rrefl.z));
        const float cloudWeight = saturate(uWeatherCloudMapParams.w);
        const float wcMask = mapCov * elevFade * (1.0f - smoothstep(1800.0f, 3200.0f, reflDist)) * cloudWeight;
        // Keep sRGB cloud reflection physically bounded [0..1] before firedodoSrgbToLinearRgb (never >1.0 pre-gamma!),
        // shaded smoothly between cool ambient underside and soft sunlit cloud matching PSSkyMain.
        const float3 baseCloudSrgb = saturate(uEepCloudColorAndDensity.xyz);
        const float3 cloudUnderside = lerp(skyHorizon, skyZenith, 0.45f) * 0.78f + baseCloudSrgb * 0.22f;
        const float3 cloudSunlit = lerp(skyHorizon * 0.85f, baseCloudSrgb, 0.72f);
        const float3 wcCol = lerp(cloudUnderside, cloudSunlit, smoothstep(0.20f, 0.85f, mapCov));
        // The colours of the sky are already those of the clouds once these are closed.
        const float maxReflBlend = isPersonalWeatherWater ? (0.76f * (1.0f - uWeatherDaylight.w)) : 0.42f;
        skyRefl = lerp(skyRefl, wcCol, wcMask * maxReflBlend);
        if (uWeatherVolCloudAndLightningParams.y > 1e-3f)
        {
            const float2 rH = normalize(R.xy + float2(1e-5f, 0.0f));
            const float lAlign = saturate(dot(rH, uWeatherVolCloudAndLightningParams.zw) * 0.5f + 0.5f);
            lightningWaterReflLin = float3(0.72f, 0.84f, 1.0f) *
                (saturate(uWeatherVolCloudAndLightningParams.y) * (0.28f + 1.45f * pow(lAlign, 4.0f)) *
                 (0.35f + 0.65f * mapCov) * max(waterSkyHdrScale, 0.45f));
        }
    }
    else
#endif
    if (cloudCov > 0.02f && abs(R.z) > 0.02f)
    {
        float2 wCloudUv = (R.xy / (abs(R.z) + 0.28f)) * 2.4f + float2(t * 0.018f, t * 0.012f);
        float wcNoise = skyValueNoise(wCloudUv) * 0.65f + skyValueNoise(wCloudUv * 2.2f + float2(4.1f, 6.7f)) * 0.35f;
        float wcMask = smoothstep(lerp(0.62f, 0.26f, cloudCov), 0.88f, wcNoise) * smoothstep(0.05f, 0.32f, abs(R.z));
        const float3 baseCloudSrgb = saturate(uEepCloudColorAndDensity.xyz);
        float3 wcCol = lerp(skyHorizon * 0.82f, baseCloudSrgb, 0.70f);
        skyRefl = lerp(skyRefl, wcCol, wcMask * min(0.62f, cloudCov * 0.75f) * (1.0f - uWeatherDaylight.w));
    }

)") + std::string(R"(
    // Evaluate water direct shadow factor once (shared by Sun/Moon glint and foam)
    const float waterNdotL = saturate(abs(dot(glintN, L)));
    float waterShadowVis = 1.0f;
    if (waterNdotL > 1e-4f)
    {
        float3 waterShadowOff = float3(0.0f, 0.0f, 0.025f) + L * 0.015f;
        waterShadowVis = computeDirectionalShadowFactorCsm(input.worldCamRel, waterShadowOff, input.shadowPosCS, waterNdotL, 0.0f, input.positionCS.xy);
        waterShadowVis *= firedodoEvalCloudShadowFactor(input.worldCamRel, L);
    }

    float3 sunGlintLin = float3(0.0f, 0.0f, 0.0f);
    const bool realisticGlintActive = seaIsUp || (uWaterGlintAndFftParams.w > 0.5f);
    if (realisticGlintActive)
    {
        // Physically based GGX Sun & Moon glitter path: always on the sea of the weather, where the size of the small
        // waves is known, and on flat water when the user wants it (RenderWaterSunGlint)
        const float3 dNdx = ddx(glintN);
        const float3 dNdy = ddy(glintN);
        const float specAaVar = clamp(dot(dNdx, dNdx) + dot(dNdy, dNdy), 0.0f, 0.35f);
        const bool eepFlagsValid = ((uEepCelestialAndWaterFlags.w & 1u) != 0u);
        const bool isSunUp = eepFlagsValid ? (uEepCelestialAndWaterFlags.x != 0u) : (L.z > 0.02f);
        const bool isMoonUp = eepFlagsValid ? ((uEepCelestialAndWaterFlags.w & 2u) != 0u) : false;
        const float sunGlintScale = clamp(uWaterGlintAndFftParams.x, 0.0f, 2.5f);
        const float moonGlintScale = clamp(uWaterGlintAndFftParams.y, 0.0f, 2.5f);
        const float moonBright = clamp(max(uEepStarAndCelestialParams.w, 0.30f), 0.15f, 2.0f);

        if (isSunUp)
        {
            // Warm golden low-sun tint shift grounded in EEP sunlight color
            const float lowSunWarmth = 1.0f - smoothstep(0.06f, 0.38f, L.z);
            const float3 sunTint = lerp(float3(1.0f, 0.99f, 0.96f), float3(1.18f, 0.94f, 0.72f), lowSunWarmth);
            const float3 sunLinCol = firedodoSrgbToLinearRgb(clamp(uEepSunColorAndIntensity.xyz, 0.0f, 2.5f)) * sunTint * waterSkyHdrScale * 2.20f;
            sunGlintLin += firedodoEvalSingleCelestialGlintLinear(
                glintN, V, L, sunLinCol, waterShadowVis, specAaVar, dist, hiddenSlope, sunGlintScale, false);

            // Twilight handoff: if both sun (low) and moon are above horizon, smoothly blend secondary moonlight shimmer
            if (isMoonUp && moonGlintScale > 1e-3f && L.z < 0.25f)
            {
                const float moonLenSq = dot(uEepMoonDirAndPhase.xyz, uEepMoonDirAndPhase.xyz);
                if (moonLenSq > 1e-5f)
                {
                    const float3 moonDir = uEepMoonDirAndPhase.xyz * rsqrt(moonLenSq);
                    if (moonDir.z > 0.01f)
                    {
                        const float twilightW = 1.0f - smoothstep(0.04f, 0.25f, L.z);
                        const float moonCloudVis = firedodoEvalCloudShadowFactor(input.worldCamRel, moonDir);
                        const float3 moonRaw = max(uEepRawMoonlightAndDistMult.xyz, float3(0.16f, 0.20f, 0.28f));
                        const float3 moonLinCol = firedodoSrgbToLinearRgb(clamp(moonRaw * float3(0.86f, 0.94f, 1.08f), 0.0f, 2.0f))
                                                * (moonBright * max(waterSkyHdrScale, 0.38f) * 1.85f);
                        sunGlintLin += firedodoEvalSingleCelestialGlintLinear(
                            glintN, V, moonDir, moonLinCol, moonCloudVis, specAaVar, dist, hiddenSlope, moonGlintScale * twilightW, true);
                    }
                }
            }
        }
        else if (isMoonUp)
        {
            // Nighttime: primary light L already tracks the Moon and casts real CSM moonlight shadows!
            const float3 moonBase = max(uEepRawMoonlightAndDistMult.xyz, uEepSunColorAndIntensity.xyz * 0.75f);
            const float3 moonLinCol = firedodoSrgbToLinearRgb(clamp(max(moonBase, float3(0.14f, 0.18f, 0.26f)) * float3(0.84f, 0.93f, 1.08f), 0.0f, 2.0f))
                                    * (moonBright * max(waterSkyHdrScale, 0.40f) * 2.15f);
            sunGlintLin += firedodoEvalSingleCelestialGlintLinear(
                glintN, V, L, moonLinCol, waterShadowVis, specAaVar, dist, hiddenSlope, moonGlintScale, true);
        }
    }
    else
    {
        float3 H = normalize(L + V);
        float NdotH = saturate(abs(dot(N, H)));
        float3 sunGlint = float3(0.0f, 0.0f, 0.0f);
        if (NdotH > 0.78f && waterShadowVis > 1e-4f)
        {
            float specBroad = pow(NdotH, 42.0f) * 0.78f * waterShadowVis;
            float specTight = (NdotH > 0.94f) ? (pow(NdotH, 280.0f) * 2.75f * waterShadowVis) : 0.0f;
            sunGlint = sunRgb * (specBroad + specTight);
        }
        sunGlintLin = firedodoSrgbToLinearRgb(max(sunGlint, 0.0f)) * waterSkyHdrScale;
    }
    sunGlintLin *= uWeatherDaylightShares.y; // nothing glitters when clouds hide the sun or the moon

    float3 punctualWaterLin = float3(0.0f, 0.0f, 0.0f);
#ifdef FIREDODO_SM66_BINDLESS
    if (uPunctualAndWaveBCounts.x > 0u)
    {
        const float3 waterScatterAlb = waterFogLin * 0.28f;
        punctualWaterLin = firedodoEvaluateBindlessPunctualLights(
            input.worldCamRel,
            N,
            V,
            waterScatterAlb,
            float3(1.0f, 1.0f, 1.0f),
            0.07f,
            0.0f,
            true,
            false);
    }
#endif
)") + std::string(R"(
#ifdef FIREDODO_SM66_BINDLESS
    if ((uPunctualAndWaveBCounts.w & 2u) != 0u && ((uPassModeAndFlags & 262144u) == 0u))
    {
        Texture2D<float4> preAlphaTex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8214u];
        Texture2D<float> sceneDepthTex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8215u];
        SamplerState sClampUnbiased = SamplerDescriptorHeap[firedodoSamplerBankBase() + 8u];
        uint rtW = 0u, rtH = 0u;
        preAlphaTex.GetDimensions(rtW, rtH);
        if (rtW > 0u && rtH > 0u)
        {
            const float2 vpSize = (uViewportAndNearZ.x > 1.0f && uViewportAndNearZ.y > 1.0f)
                ? uViewportAndNearZ.xy
                : float2(rtW, rtH);
            const float2 invVp = 1.0f / vpSize;
            const float2 screenUv = clamp(input.positionCS.xy * invVp, invVp * 0.5f, 1.0f - invVp * 0.5f);
            const int2 maxPx = int2(int(rtW) - 1, int(rtH) - 1);
            const int2 currPx = clamp(int2(screenUv * float2(rtW, rtH)), int2(0, 0), maxPx);
            const bool revZ = isMainReverseZActive();
            // Without it the edge of the water on a flat beach jumps several pixels from picture to picture
            const float2 pictureShift = seaIsUp ? firedodoWaterPictureShift() : 0.0f;

            const float rawD = sceneDepthTex.Load(int3(currPx, 0));
            const bool isSkyDepth = revZ ? (rawD <= 1e-6f) : (rawD >= 0.999999f);
            float waterThickness = 64.0f;
            float3 scenePos = float3(0.0f, 0.0f, 0.0f);
            if (!isSkyDepth)
            {
                scenePos = reconstructWaterScenePosCamRel(screenUv, rawD, pictureShift);
                waterThickness = max(length(scenePos) - dist, 0.0f);
            }

            float opaqueWaterThickness = waterThickness;
            bool isShoreSkyDepth = isSkyDepth;
            float3 shoreScenePos = scenePos;
            const bool shoreDepthKept = ((uEepCelestialAndWaterFlags.w & 16u) != 0u) || ((uPunctualAndWaveBCounts.w & 2048u) != 0u);
            Texture2D<float> shoreDepthTex = ResourceDescriptorHeap[uSrvHeapFrameBase + (shoreDepthKept ? 8227u : 8215u)];
            if (shoreDepthKept)
            {
                const float rawShoreD = shoreDepthTex.Load(int3(currPx, 0));
                isShoreSkyDepth = revZ ? (rawShoreD <= 1e-6f) : (rawShoreD >= 0.999999f);
                opaqueWaterThickness = 64.0f;
                if (!isShoreSkyDepth)
                {
                    shoreScenePos = reconstructWaterScenePosCamRel(screenUv, rawShoreD, pictureShift);
                    opaqueWaterThickness = max(length(shoreScenePos) - dist, 0.0f);
                }
            }
            const float shoreDepthZ = isShoreSkyDepth ? 64.0f : max(input.worldCamRel.z - shoreScenePos.z, 0.0f);

            // Feather water out smoothly over sheer (alpha-blend) mesh beaches too, instead of staying opaque until Z-clip.
            const bool sheerLandHere = seaIsUp && (waterThickness < opaqueWaterThickness) &&
                (scenePos.z + uCameraOriginAndTime.z < firedodoSeaLand(scenePos.xy + uCameraOriginAndTime.xy) + 0.20f);
            const float shoreThickness = sheerLandHere ? waterThickness : opaqueWaterThickness;
            // The sea of the weather mirrors no more than water does, so it can be seen all the way in to its edge.
            const float shoreFade = isUnderwaterView ? 1.0f : smoothstep(0.0f, seaIsUp ? 0.18f : 0.35f, shoreThickness);
            if (shoreFade <= 1e-4f)
            {
                return float4(0.0f, 0.0f, 0.0f, 0.0f);
            }
            float waterAlpha = shoreFade; // foam hides the sand also where the water is thin

            // R80 (A10): Honor EEP scaleAbove/scaleBelow refraction distortion and blurMultiplier.
            const float eepRefractCoeff = isUnderwaterView
                ? clamp(uEepWaterRefractAndBlur.z * 0.24f, 0.002f, 0.12f)
                : clamp(uEepWaterRefractAndBlur.y * 1.05f, 0.002f, 0.10f);
            const float refractScale = eepRefractCoeff * min(waterThickness, 2.0f) * shoreFade / max(1.0f + dist * 0.10f, 1.0f);
            const float2 refractedUv = clamp(screenUv + N.xy * refractScale, invVp * 1.5f, 1.0f - invVp * 1.5f);

            // 4-corner bilinear footprint depth guard -> 0.000 foreground pole bleed
            const float2 exactRefrPx = refractedUv * float2(rtW, rtH) - 0.5f;
            const int2 b00 = clamp(int2(floor(exactRefrPx)), int2(0, 0), maxPx);
            const int2 b11 = clamp(b00 + int2(1, 1), int2(0, 0), maxPx);
            const float d00 = sceneDepthTex.Load(int3(b00.x, b00.y, 0));
            const float d10 = sceneDepthTex.Load(int3(b11.x, b00.y, 0));
            const float d01 = sceneDepthTex.Load(int3(b00.x, b11.y, 0));
            const float d11 = sceneDepthTex.Load(int3(b11.x, b11.y, 0));
            const float nearestRawD = revZ
                ? max(max(d00, d10), max(d01, d11))
                : min(min(d00, d10), min(d01, d11));
            const bool nearestIsSky = revZ ? (nearestRawD <= 1e-6f) : (nearestRawD >= 0.999999f);

            bool refractValid = false;
            float optThickness = waterThickness;
            float3 candPos = float3(0.0f, 0.0f, 0.0f);
            if (!nearestIsSky)
            {
                candPos = reconstructWaterScenePosCamRel(refractedUv, nearestRawD, pictureShift);
                const float candDist = length(candPos);
                refractValid = (candDist >= dist - 0.005f) &&
                               (isUnderwaterView || (candPos.z <= max(input.worldCamRel.z, waterSurfCamRelZ) + 0.02f));
                if (refractValid)
                {
                    optThickness = max(candDist - dist, waterThickness * 0.4f);
                }
            }
            else
            {
                refractValid = isUnderwaterView || isSkyDepth;
            }

            float3 refractedSceneLin = refractValid
                ? max(preAlphaTex.SampleLevel(sClampUnbiased, refractedUv, 0.0f).rgb, 0.0f)
                : max(preAlphaTex.Load(int3(currPx, 0)).rgb, 0.0f);
            const float eepBlurPx = clamp(abs(uEepWaterRefractAndBlur.w) * 28.0f, 0.0f, 3.5f);
            if (refractValid && eepBlurPx > 0.15f)
            {
                const float2 bStep = invVp * eepBlurPx;
                float3 bSum = refractedSceneLin * 2.0f;
                bSum += max(preAlphaTex.SampleLevel(sClampUnbiased, clamp(refractedUv + float2( bStep.x, 0.0f), invVp, 1.0f - invVp), 0.0f).rgb, 0.0f);
                bSum += max(preAlphaTex.SampleLevel(sClampUnbiased, clamp(refractedUv + float2(-bStep.x, 0.0f), invVp, 1.0f - invVp), 0.0f).rgb, 0.0f);
                bSum += max(preAlphaTex.SampleLevel(sClampUnbiased, clamp(refractedUv + float2(0.0f,  bStep.y), invVp, 1.0f - invVp), 0.0f).rgb, 0.0f);
                bSum += max(preAlphaTex.SampleLevel(sClampUnbiased, clamp(refractedUv + float2(0.0f, -bStep.y), invVp, 1.0f - invVp), 0.0f).rgb, 0.0f);
                refractedSceneLin = bSum * (1.0f / 6.0f);
            }

            float3 envReflLin = firedodoSrgbToLinearRgb(clamp(skyRefl, 0.0f, 5.0f)) * waterSkyHdrScale + lightningWaterReflLin;
            const float shoreFoamStr = clamp(uWaterTerrainHeightParams.w, 0.0f, 1.5f);
            const bool foamMayLieHere = !isUnderwaterView && (seaIsUp || shoreFoamStr > 1e-3f);
            FiredodoWhiteLight white = (FiredodoWhiteLight)0;
            if (foamMayLieHere)
            {
                white = firedodoOutdoorWhiteLight(glintN);
            }
            const bool whiteByProbes = foamMayLieHere && !white.classicMode;
            const float probeAmb = max(0.0f, uReflectionProbeParams.w);
            const float2 skyAndRoof = (seaIsUp || (foamMayLieHere && uWeatherDaylight.w > 0.0f))
                ? firedodoEvalSkyAndRoof(input.worldCamRel + uCameraOriginAndTime.xyz, glintN, false)
                : float2(1.0f, 0.0f);
            const float skyOpen = skyAndRoof.x;
            if (isBindlessCapturedIblActive() && uReflectionProbePosRadius.w > 0.0f &&
                isfinite(uReflectionProbePosRadius.w) && uReflectionProbeParams.z > 0.5f)
            {
                const float3 pOff = (input.worldCamRel - uReflectionProbePosRadius.xyz) / uReflectionProbePosRadius.w;
                const float pOffSq = dot(pOff, pOff);
                if (pOffSq < 1.0f)
                {
                    const float pW = 1.0f - smoothstep(0.64f, 1.0f, pOffSq);
                    const float projR = dot(pOff, Rrefl);
                    const float sExit = sqrt(max(0.0f, projR * projR + 1.0f - pOffSq)) - projR;
                    float3 cubeDir = pOff + sExit * Rrefl;
                    // The automatic probe is a picture of everything around the camera and has no walls of its own.
                    // Its whole sky has one colour, so in the open the sea mirrors the real sky, near as far.
                    const bool openProbe = seaIsUp && (uReflectionProbeParams.z > 1.5f);
                    const float mirrored = (openProbe && !isUnderwaterView) ? pW * (1.0f - skyOpen) : pW;
                    if (openProbe)
                    {
                        cubeDir = Rrefl;
                    }
                    if (!isUnderwaterView && cubeDir.z < 0.02f)
                    {
                        cubeDir = normalize(float3(cubeDir.x, cubeDir.y, 0.02f));
                    }
                    const float3 cRad = max(0.0f, firedodoSampleReflProbeCubeLevel(
                        cubeDir, max(0.25f, seaBlur * max(0.0f, uReflectionProbeParams.x))).rgb);
                    envReflLin = lerp(envReflLin, cRad, mirrored);
                    if (whiteByProbes && uReflectionProbeParams.y > 0.5f)
                    {
                        const float projN = dot(pOff, glintN);
                        const float exitN = sqrt(max(0.0f, projN * projN + 1.0f - pOffSq)) - projN;
                        const float3 cIrr = max(0.0f, firedodoSampleIrrProbeCubeLevel(
                            openProbe ? glintN : (pOff + exitN * glintN), 0.0f).rgb) * probeAmb;
                        white.sky = lerp(white.sky, lerp(white.plain, cIrr, min(probeAmb, 1.0f)), pW);
                    }
                }
            }
            if (uPunctualAndWaveBCounts.z > 0u)
            {
                // Straight up and not glintN: how far a room probe reaches depends on it, and that must not change from
                // one ripple to the next.
                firedodoEvaluateBindlessMultiProbes(
                    input.worldCamRel, Rrefl, float3(0.0f, 0.0f, 1.0f), max(seaBlur, 0.05f), whiteByProbes ? probeAmb : 1.0f, whiteByProbes,
                    white.plain, 0.0f, envReflLin, white.sky);
            }
            if (foamMayLieHere && uWeatherDaylight.w > 0.0f)
            {
                // The same light as on the other surfaces outdoors (deck in shadeLitMeshCommonWithGlow)
                const float deck = uWeatherDaylight.w * skyOpen;
                const float3 deckLight = firedodoOvercastLight(glintN.z);
                const float roofed = firedodoLightUnderRoof(uWeatherDaylight.w * skyAndRoof.y, uCameraOriginAndTime.xyz);
                white.sky = lerp(white.sky * (white.classicMode ? pow(roofed, 1.0f / 2.2f) : roofed),
                    white.classicMode ? (firedodoLinearToSrgbRgb(deckLight * (1.0f / 1.1f)) * (1.0f / 0.9f)) : deckLight, deck);
            }

            // 9-step adaptive SSR raymarch + 2-step binary refinement + open-sky early exit
)") + std::string(R"(
            float3 ssrColorLin = envReflLin;
            float ssrWeight = 0.0f;
            if (!isUnderwaterView && dist < 180.0f && R.z > 0.0f && R.z < 0.76f)
            {
                const float3 rayStart = input.worldCamRel + float3(0.0f, 0.0f, 0.02f);
                const float maxRayDist = clamp(dist * 1.25f + 12.0f, 14.0f, 88.0f);
                float prevT = 0.0f;
                uint consecutiveSkyHits = 0u;
                [loop]
                for (uint si = 0u; si < 9u; ++si)
                {
                    const float f = (float(si) + 0.5f) * (1.0f / 9.0f);
                    const float curT = maxRayDist * (0.055f * f + 0.945f * f * f);
                    const float3 samplePos = rayStart + Rrefl * curT;
                    const float4 clipP = mul(uMainViewProj, float4(samplePos, 1.0f));
                    if (clipP.w <= 0.05f)
                    {
                        break;
                    }
                    const float invClipW = rcp(clipP.w);
                    const float2 stepUv = float2(clipP.x * invClipW * 0.5f + 0.5f, 0.5f - clipP.y * invClipW * 0.5f);
                    if (stepUv.x <= 0.004f || stepUv.x >= 0.996f || stepUv.y <= 0.004f || stepUv.y >= 0.996f)
                    {
                        break;
                    }
                    const int2 stepPx = clamp(int2(stepUv * float2(rtW, rtH)), int2(0, 0), maxPx);
                    const float stepSceneD = sceneDepthTex.Load(int3(stepPx, 0));
                    const bool stepSky = revZ ? (stepSceneD <= 1e-6f) : (stepSceneD >= 0.999999f);
                    if (stepSky)
                    {
                        ++consecutiveSkyHits;
                        if (si >= 2u && R.z > 0.22f && consecutiveSkyHits >= 2u)
                        {
                            break;
                        }
                    }
                    else
                    {
                        consecutiveSkyHits = 0u;
                        const float rayD = clipP.z * invClipW;
                        const bool crossed = revZ ? (rayD < stepSceneD) : (rayD > stepSceneD);
                        if (crossed)
                        {
                            float loT = prevT;
                            float hiT = curT;
                            float2 hitUv = stepUv;
                            float hitSceneD = stepSceneD;
                            [unroll]
                            for (uint bi = 0u; bi < 2u; ++bi)
                            {
                                const float midT = 0.5f * (loT + hiT);
                                const float4 midClip = mul(uMainViewProj, float4(rayStart + Rrefl * midT, 1.0f));
                                if (midClip.w > 0.05f)
                                {
                                    const float invMidW = rcp(midClip.w);
                                    const float2 midUv = float2(midClip.x * invMidW * 0.5f + 0.5f, 0.5f - midClip.y * invMidW * 0.5f);
                                    if (midUv.x > 0.002f && midUv.x < 0.998f && midUv.y > 0.002f && midUv.y < 0.998f)
                                    {
                                        const int2 midPx = clamp(int2(midUv * float2(rtW, rtH)), int2(0, 0), maxPx);
                                        const float midD = sceneDepthTex.Load(int3(midPx, 0));
                                        const bool midSky = revZ ? (midD <= 1e-6f) : (midD >= 0.999999f);
                                        const float midRayD = midClip.z * invMidW;
                                        if (!midSky && (revZ ? (midRayD < midD) : (midRayD > midD)))
                                        {
                                            hiT = midT;
                                            hitUv = midUv;
                                            hitSceneD = midD;
                                        }
                                        else
                                        {
                                            loT = midT;
                                        }
                                    }
                                }
                            }
                            const float3 hitScenePos = reconstructWaterScenePosCamRel(hitUv, hitSceneD, 0.0f);
                            const float hitSceneDist = length(hitScenePos);
                            const float rayEndDist = length(rayStart + Rrefl * hiT);
                            const float gap = rayEndDist - hitSceneDist;
                            const float maxThick = max(0.85f, hiT * 0.26f);
                            if (gap >= -0.08f && gap < maxThick && hitSceneDist > dist * 0.72f)
                            {
                                const float edgeDist = min(min(hitUv.x, 1.0f - hitUv.x), min(hitUv.y, 1.0f - hitUv.y));
                                const float edgeVig = smoothstep(0.004f, 0.095f, edgeDist);
                                const float travelFade = 1.0f - smoothstep(0.72f, 1.0f, hiT / maxRayDist);
                                const float backFade = 1.0f - smoothstep(0.55f, 0.90f, dot(R, V));
                                const float elevFade = smoothstep(0.0f, 0.04f, R.z) * (1.0f - smoothstep(0.60f, 0.76f, R.z));
                                const float distFade = 1.0f - smoothstep(150.0f, 180.0f, dist);
                                ssrColorLin = max(preAlphaTex.SampleLevel(sClampUnbiased, hitUv, 0.0f).rgb, 0.0f);
                                ssrWeight = saturate(edgeVig * travelFade * backFade * elevFade * distFade);
                                break;
                            }
                        }
                    }
                    prevT = curT;
                }
            }

            // Rough water smears out what stands around it.
            ssrWeight *= 1.0f - 0.65f * smoothstep(0.24f, 0.46f, seaBlur);
            const float3 finalReflLin = lerp(envReflLin, ssrColorLin, ssrWeight);
            float waterRtReflWeight = 0.0f;
            float3 hdrOut;
            if (isUnderwaterView)
            {
                // Stock underWaterF.glsl: NO 64m Beer-Lambert on sky and NO double uwSurfFog!
                // Composite Snell's window and fog ONCE over camera-to-water-surface distance l = dist.
                const float snellWin = smoothstep(0.50f, 0.76f, NdotV);
                const float3 internalRefl = lerp(waterFogLin * 0.45f, envReflLin * 0.55f, 0.40f);
                const float3 surfaceAboveLin = lerp(internalRefl, refractedSceneLin + sunGlintLin * 0.45f, snellWin) + punctualWaterLin;
                hdrOut = firedodoApplyStockWaterFogStepLinear(surfaceAboveLin, dist, rayDirZ, waterFogLin, kdUw, waterKs, waterE0, false);
            }
            else
            {
                float3 refractedSceneForWater = refractedSceneLin;
                const bool seabedSeen = (refractValid && !nearestIsSky) || (!refractValid && !isSkyDepth);
                const float3 seabedCamRel = (refractValid && !nearestIsSky) ? candPos : scenePos;
                bool causticAlphaOverlay = false;
                if (shoreDepthKept)
                {
                    const int2 causticPx = (refractValid && !nearestIsSky)
                        ? clamp(int2(refractedUv * float2(rtW, rtH)), int2(0, 0), maxPx)
                        : currPx;
                    const float rawCausticSceneD = sceneDepthTex.Load(int3(causticPx, 0));
                    const float rawCausticShoreD = shoreDepthTex.Load(int3(causticPx, 0));
                    causticAlphaOverlay = revZ
                        ? (rawCausticSceneD > rawCausticShoreD + 1e-6f)
                        : (rawCausticSceneD + 1e-6f < rawCausticShoreD);
                }
                if (((uPunctualAndWaveBCounts.w & 32768u) != 0u) && seabedSeen && !causticAlphaOverlay)
                {
                    const float3 seabedWorldPos = seabedCamRel + uCameraOriginAndTime.xyz;
                    const float seabedShadowVis =
                        computeDirectionalShadowFactorCsm(
                            seabedCamRel, float3(0.0f, 0.0f, 0.04f), input.shadowPosCS, max(L.z, 0.25f), 0.0f, input.positionCS.xy) *
                        firedodoEvalCloudShadowFactor(seabedCamRel, L);
                    refractedSceneForWater *= 1.0f + firedodoEvalWaterCausticsLinear(
                        seabedWorldPos, regionWaterZ, false, seabedShadowVis);
                }
                if (seaIsUp)
                {
                    // The light has gone down to what is seen and up again. Water that mirrors only 2 % straight down
                    // would hardly be there without this.
                    const float seabedDepth = seabedSeen ? max(input.worldCamRel.z - seabedCamRel.z, 0.0f) : 64.0f;
                    refractedSceneForWater *= firedodoSeaLightLeft(waterFogLin, optThickness + 1.1f * seabedDepth);
                }
                // Stock waterFogF.glsl + waterHazeF.glsl: 0.0343446024 * kdAbove Beer-Lambert + stock waterFogLin * L in-scatter
                float3 underwaterBodyLin = firedodoApplyStockWaterFogStepLinear(
                    refractedSceneForWater, optThickness, rayDirZ, waterFogLin, kdAbove, waterKs, 0.0f, true);
                const float nativeReflectance = clamp(0.05f + 0.92f * pow(1.0f - NdotV, 3.6f), 0.05f, 0.97f);
                const float reflectionWeight = firedodoAboveWaterReflectionWeight(NdotV, nativeReflectance, seaIsUp);

                // Wave-crest subsurface scattering (emerald/turquoise backlit translucency through thin 3D wave peaks)
                const float waveCrest01 = smoothstep(0.25f, 1.0f, seaZ / max(uWaterSeaShape.x, 0.05f)) * saturate(uWaterSeaShape.x * 1.2f);
                const float backLitSun = pow(saturate(dot(-V, L) * 0.5f + 0.5f), 2.6f) * saturate(L.z * 2.5f + 0.25f);
                const float3 sunLinSss = firedodoSrgbToLinearRgb(clamp(uEepSunColorAndIntensity.xyz, 0.0f, 2.5f)) * waterSkyHdrScale;
                const float3 skyLinSss = firedodoSrgbToLinearRgb(clamp(uEepSkyHorizonAndHaze.xyz, 0.0f, 2.5f)) * waterSkyHdrScale;
                if (waveCrest01 > 0.04f && optThickness > 0.35f)
                {
                    const float deepCrestW = smoothstep(0.35f, 2.20f, optThickness) * waveCrest01;
                    const float3 sssTintLin = max(waterFogLin, float3(0.015f, 0.08f, 0.11f)) * float3(0.45f, 1.32f, 1.18f);
                    underwaterBodyLin += sssTintLin * (sunLinSss * (0.62f * backLitSun * (0.35f + 0.65f * waterShadowVis)) + skyLinSss * 0.20f) * (deepCrestW * 0.92f * shoreFade);
                }
)") + std::string(R"(
                // Foam. The ocean pass says which share of the water is white here, near as well as far away, and
                // the pattern covers just that share. It is lit like any other white surface.
                const float effShoreDepth = lerp(shoreDepthZ, opaqueWaterThickness, 0.22f);
                const float roughSea01 = seaIsUp ? saturate(uWaterSeaShape.x * 0.9f) : 0.0f;
                float foamCover = 0.0f;     // how much of the pixel is white
                float foamFresh = 0.0f;     // 1 = thick from the wave that breaks, 0 = thin leftovers
                float bubbles = 0.0f;       // air under the surface, which makes the water around the foam lighter
                float foamHollows = 1.0f;   // less of the sky reaches down between the lumps of the foam
                float3 foamN = glintN;
#ifdef FIREDODO_SM66_BINDLESS
                Texture2D<float4> foamPattern = ResourceDescriptorHeap[uSrvHeapFrameBase + 8220u];
                SamplerState patternSamp = SamplerDescriptorHeap[firedodoSamplerBankBase() + 9u];
                if (seaIsUp)
                {
                    Texture2DArray<float4> foamMaps = ResourceDescriptorHeap[uSrvHeapFrameBase + 8193u];
                    SamplerState mapSamp = SamplerDescriptorHeap[firedodoSamplerBankBase() + 13u];
                    const float openShare = uWaterSeaLook.y * smoothstep(0.35f, 1.0f, seaLeft);
                    const float inStreaks = kOceanFoamInStreaks * uWaterSeaLook.z;
                    const float2 place = restWorldXY - uWaterSeaDirAndFoamShift.zw;
                    float2 foam = firedodoOceanFoamAt(
                        foamMaps, mapSamp, restWorldXY, restDx, restDy, uWaterFoamMiddle, openShare, seaCrest, place);
                    foam.y *= 1.0f - inStreaks;
                    if (max(foam.x, foam.y) > 1e-3f)
                    {
                        const float2 cover = firedodoOceanFoamCover(
                            foam, foamPattern, patternSamp, place, restDx, restDy, seaPrint);
                        foamFresh = cover.y;
                        foamCover = cover.x * lerp(0.72f, 0.96f, foamFresh);
                        bubbles = saturate(max(foam.x, foam.y) * 1.6f) * 0.55f;
                        if (foamCover > 0.02f && dist < 48.0f)
                        {
                            // The foam is lumpy, about 3 cm high.
                            const float2 at = mul(kOceanFoamTurn, place) + float2(0.37f, 0.61f);
                            const float2 atDx = mul(kOceanFoamTurn, restDx);
                            const float2 atDy = mul(kOceanFoamTurn, restDy);
                            const float h0 = foamPattern.SampleGrad(patternSamp, at, atDx, atDy).r;
                            const float hx = foamPattern.SampleGrad(patternSamp, at + float2(0.0085f, 0.0f), atDx, atDy).r;
                            const float hy = foamPattern.SampleGrad(patternSamp, at + float2(0.0f, 0.0085f), atDx, atDy).r;
                            const float lumpy = 1.0f - smoothstep(18.0f, 48.0f, dist);
                            const float2 lumps = mul(float2(hx - h0, hy - h0), kOceanFoamTurn) * (3.0f * lumpy);
                            foamN = normalize(glintN - float3(lumps, 0.0f));
                            foamHollows = 1.0f + 0.28f * (h0 - 0.55f) * lumpy;
                        }
                    }
                    if (inStreaks * openShare > 1e-4f)
                    {
                        const float streaks = firedodoOceanStreaks(
                            foamPattern, patternSamp, restWorldXY, restDx, restDy, uWaterStreakAxisAndShift, inStreaks * openShare);
                        const float both = 1.0f - (1.0f - foamCover) * (1.0f - streaks);
                        foamFresh *= foamCover / max(both, 1e-3f);
                        foamCover = both;
                    }
                }
)") + std::string(R"(
                // Where the water meets a beach, a wall, a post or a boat
                const float kEdgeFoamSeenM = 140.0f;
                if (shoreFoamStr > 1e-3f && dist < kEdgeFoamSeenM)
                {
                    const float reach = 0.50f + 0.50f * min(uWaterSeaShape.x, 1.2f);
                    float avatarFoamScale = 1.0f;
                    [unroll]
                    for (uint ai = 0u; ai < 16u; ++ai)
                    {
                        const float4 av = uWaterAvatarNoFoam[ai];
                        if (av.w > 0.5f)
                        {
                            const float avRad = max(av.z, reach + 0.25f);
                            avatarFoamScale *= smoothstep(avRad * 0.72f, avRad * 1.18f, length(worldXY - av.xy));
                        }
                    }
                    if (avatarFoamScale > 0.005f)
                    {
                    float edgeDepthZ = shoreDepthZ;
                    float3 bank = kFiredodoNoBank;
                    // shoreDepthTex has only solid things. A beach whose texture lets one see through is not one of them, but
                    // the land under the waves knows it, and it knows no fish.
                    if (seaIsUp && waterThickness < opaqueWaterThickness &&
                        scenePos.z + uCameraOriginAndTime.z < firedodoSeaLand(scenePos.xy + uCameraOriginAndTime.xy) + 0.15f)
                    {
                        edgeDepthZ = max(input.worldCamRel.z - scenePos.z, 0.0f);
                        bank.xy = firedodoSeaLandRises(scenePos.xy + uCameraOriginAndTime.xy);
                        bank.z = edgeDepthZ - dot(bank.xy, input.worldCamRel.xy - scenePos.xy);
                    }
                    const float slowlyDeeper = 1.0f - smoothstep(0.10f, 0.60f, edgeDepthZ / reach);
                    const float2 place = restWorldXY - uWaterSeaDirAndFoamShift.zw;
                    const float taken = firedodoWaterTakenUp(
                        shoreDepthTex, sClampUnbiased, float2(rtW, rtH), input.worldCamRel, reach * (1.0f + 2.0f * slowlyDeeper),
                        firedodoEdgeAskew(place, seaPrint), bank);
                    if (taken > 0.0f)
                    {
                        const float wash = 0.5f + 0.5f * sin(activeWaveT * 1.25f + 9.0f * firedodoWeatherNoise2D(place * 0.13f) + 4.0f * taken);
                        const float2 foam = firedodoEdgeFoam(taken, wash, shoreFoamStr) * (1.0f - smoothstep(0.7f * kEdgeFoamSeenM, kEdgeFoamSeenM, dist)) * avatarFoamScale;
                        // It is finer than the foam of the open sea.
                        const float2 cover = firedodoOceanFoamCover(
                            foam, foamPattern, patternSamp, place * 1.7f + 0.41f, restDx * 1.7f, restDy * 1.7f, seaPrint * 1.7f);
                        const float white01 = cover.x * lerp(0.78f, 0.96f, cover.y);
                        const float both = 1.0f - (1.0f - foamCover) * (1.0f - white01);
                        foamFresh = (foamFresh * foamCover + cover.y * white01) / max(foamCover + white01, 1e-3f);
                        foamCover = both;
                        bubbles = max(bubbles, saturate(foam.y * 1.6f) * 0.55f);
                    }
                    }
                }
#endif
                foamCover *= smoothstep(0.0f, 0.06f, shoreThickness);
                const float3 whiteLit = firedodoWhiteSurface(white, saturate(dot(foamN, white.sunDir)), waterShadowVis);
                if (bubbles > 1e-3f)
                {
                    underwaterBodyLin = lerp(underwaterBodyLin, max(underwaterBodyLin, whiteLit * float3(0.07f, 0.20f, 0.22f)), bubbles * shoreFade);
                }

                // Nothing is mirrored where foam lies.
                waterRtReflWeight = reflectionWeight * shoreFade * (1.0f - foamCover);
                hdrOut = lerp(underwaterBodyLin, finalReflLin, reflectionWeight * shoreFade) +
                         (sunGlintLin * (1.0f - foamCover) + punctualWaterLin) * shoreFade;
                if (foamCover > 1e-3f)
                {
                    const float3 foamAlbedo = lerp(float3(0.76f, 0.81f, 0.84f), float3(0.91f, 0.94f, 0.95f), foamFresh) * foamHollows;
                    float3 litFoamLin = whiteLit * foamAlbedo + lightningWaterReflLin * 0.32f;
#ifdef FIREDODO_SM66_BINDLESS
                    if (uPunctualAndWaveBCounts.x > 0u)
                    {
                        litFoamLin += firedodoEvaluateBindlessPunctualLights(
                            input.worldCamRel, foamN, V, foamAlbedo, float3(0.0f, 0.0f, 0.0f), 0.95f, 0.0f, false, false);
                    }
#endif
                    waterAlpha = 1.0f - (1.0f - foamCover) * (1.0f - shoreFade);
                    hdrOut = lerp(hdrOut, litFoamLin, foamCover / waterAlpha);
                }

                // Weather Phase 6: Calm shallow Shore Rim Ice crust in deep sub-zero cold (<= -4 C)
                // Breaks up naturally in rough seas and hugs calm winter bays/beaches.
                const uint waterThermalFlags = uint(uWeatherTempParams.w + 0.5f);
                if ((waterThermalFlags & 8u) != 0u && effShoreDepth < 0.92f)
                {
                    const float shoreIceTemp = (1.0f - smoothstep(-11.0f, -3.5f, uWeatherTempParams.x)) * saturate(uWeatherTempParams.z);
                    const float calmSeaGate = 1.0f - smoothstep(0.28f, 0.78f, roughSea01);
                    const float shoreIcePow = shoreIceTemp * calmSeaGate;
                    if (shoreIcePow > 0.02f)
                    {
                        const float iceN0 = firedodoWeatherNoise2D(worldXY * 0.55f + float2(-4.7f, 6.3f));
                        const float iceN1 = firedodoWeatherNoise2D(worldXY * 2.40f + float2(iceN0 * 1.3f, -iceN0 * 1.1f));
                        const float iceCrackN = abs(firedodoWeatherNoise2D(worldXY * 3.80f + float2(9.1f, -3.4f)) - 0.5f);
                        const float icePlate = iceN0 * 0.62f + iceN1 * 0.38f;
                        const float reachDepth = lerp(0.22f, 0.85f, shoreIcePow) * (0.58f + 0.62f * icePlate);
                        const float iceEdgeFeather = smoothstep(0.010f, 0.075f, opaqueWaterThickness);
                        const float shelfMask = (1.0f - smoothstep(reachDepth * 0.45f, reachDepth, effShoreDepth)) *
                                                iceEdgeFeather * shoreIcePow * smoothstep(0.24f, 0.62f, icePlate + shoreIcePow * 0.35f);
                        const float floeCrack = 1.0f - smoothstep(0.0f, 0.042f, iceCrackN);
                        const float iceAlpha = saturate(shelfMask * (0.94f - floeCrack * 0.38f));
                        if (iceAlpha > 0.01f)
                        {
                            const float3 iceN = normalize(float3((iceN1 - 0.5f) * 0.14f, (iceN0 - 0.5f) * 0.14f, 1.0f));
                            const float iceNdotL = saturate(dot(iceN, L) * 0.75f + 0.25f);
                            const float3 iceAlb = lerp(float3(0.54f, 0.70f, 0.84f), float3(0.82f, 0.88f, 0.94f), saturate(shelfMask * 0.85f + floeCrack * 0.35f));
                            const float3 iceLit = (sunLinSss * (max(L.z, 0.05f) * iceNdotL * (0.20f + 0.80f * waterShadowVis) * 0.72f) +
                                                   skyLinSss * 0.36f +
                                                   firedodoSrgbToLinearRgb(clamp(uEepAmbientColorAndProbeAmb.xyz, 0.0f, 2.5f)) * (0.22f * waterSkyHdrScale)) * iceAlb +
                                                  finalReflLin * lerp(0.22f, 0.36f, saturate(1.0f - shelfMask * 0.5f)) +
                                                  lightningWaterReflLin * 0.28f;
                            hdrOut = lerp(hdrOut, iceLit, iceAlpha * shoreFade);
                            waterRtReflWeight *= (1.0f - iceAlpha * 0.72f);
                        }
                    }
                }
                if (dist > 8.0f)
                {
                    const float airFogDist = max(dist - 8.0f, 0.0f);
                    const float airFog = saturate(1.0f - exp(-airFogDist * 0.0014f * clamp(uEepSkyHorizonAndHaze.w, 0.25f, 2.5f)));
                    const float3 airHazeLin = firedodoSrgbToLinearRgb(clamp(uEepSkyHorizonAndHaze.xyz, 0.0f, 5.0f)) * waterSkyHdrScale;
                    hdrOut = lerp(hdrOut, airHazeLin, airFog * 0.42f * waterAlpha);
                    waterRtReflWeight *= saturate(1.0f - airFog * 0.42f * shoreFade);
                }
#if defined(FIREDODO_SM66_BINDLESS) && defined(FIREDODO_HDR_WORLD_RTV)
                hdrOut = firedodoApplyVolFogFroxel3dLinear(hdrOut, input.positionCS.xy, dist, waterAlpha);
#endif
            }

#ifdef FIREDODO_HDR_WORLD_RTV
            // Stamp water coverage into unified log-domain optical depth (UAV 8223u) so PSDxrHdrComposite
            // never stamps raw 1-spp underwater seabed / dock-piling DXR deltas on top of the water surface.
            if (uDxrPhase2Params.y > 0.5f && ((uPassModeAndFlags & 262144u) == 0u) && waterAlpha > 0.004f)
            {
                const uint waterTauQ = min(uint(-log(max(1.0f - saturate(waterAlpha), 1e-4f)) * 4096.0f + 0.5f), 40960u);
                if (waterTauQ > 0u)
                {
                    RWTexture2D<uint> uOptDepth = ResourceDescriptorHeap[uSrvHeapFrameBase + 8223u];
                    InterlockedAdd(uOptDepth[uint2(input.positionCS.xy)], waterTauQ);
                }
            }
)") + std::string(R"(
            if (uDxrPhase2Params.w > 0.5f && ((uPassModeAndFlags & 262144u) == 0u) && !isUnderwaterView && waterRtReflWeight > 0.01f)
            {
                const float wInvL1 = rcp(max(abs(N.x) + abs(N.y) + abs(N.z), 1e-8f));
                float2 wOct = N.xy * wInvL1;
                if (N.z < 0.0f)
                {
                    wOct = (1.0f - abs(wOct.yx)) * float2(wOct.x >= 0.0f ? 1.0f : -1.0f, wOct.y >= 0.0f ? 1.0f : -1.0f);
                }
                wOct = wOct * 0.5f + 0.5f;
                const uint2 wPx = uint2(input.positionCS.xy);
                RWTexture2D<float4> uWaterRtSurf = ResourceDescriptorHeap[uSrvHeapFrameBase + 8224u];
                RWTexture2D<float4> uWaterRtPrev = ResourceDescriptorHeap[uSrvHeapFrameBase + 8196u];
                uWaterRtSurf[wPx] = float4(wOct.x, wOct.y, saturate(waterRtReflWeight), clamp(dist, 0.05f, 512.0f));
                uWaterRtPrev[wPx] = float4(firedodoSanitizeHdrRgb(finalReflLin), 1.0f);
            }
            return float4(firedodoSanitizeHdrRgb(hdrOut), waterAlpha);
#elif defined(FIREDODO_SDR_WORLD_RTV)
            return float4(firedodoSdrDecodeRgb(firedodoLinearToSrgbRgb(hdrOut)), waterAlpha);
#else
            return float4(firedodoLinearToSrgbRgb(hdrOut), waterAlpha);
#endif
        }
    }
#endif

    // Non-bindless / disabled-SSR fallback path (stock waterFogF.glsl linear fog)
    float fresnelBase = pow(1.0f - NdotV, 2.2f);
    float fresnel = isUnderwaterView
        ? clamp(0.24f + 0.74f * fresnelBase, 0.24f, 0.98f)
        : clamp(0.32f + 0.66f * fresnelBase, 0.32f, 0.98f);
    float viewCos = max(abs(V.z), 0.06f);
    float waterColumnPath = (dist * 0.38f + 3.5f) / viewCos;
    const float activeFallbackKd = isUnderwaterView ? kdUw : kdAbove;
    float waterFogFactor = (activeFallbackKd > 1e-7f)
        ? saturate(1.0f - exp(-0.0343446024f * activeFallbackKd * waterColumnPath))
        : 0.0f;
    const float3 skyReflLin = firedodoSrgbToLinearRgb(clamp(skyRefl, 0.0f, 5.0f)) * waterSkyHdrScale;
    const float3 sunGlintLinFb = sunGlintLin;
    float3 hdrFallback;
    if (isUnderwaterView)
    {
        float snellWindow = smoothstep(0.52f, 0.76f, NdotV);
        float3 internalReflLin = lerp(waterFogLin * 0.45f, skyReflLin * 0.55f, 0.40f);
        float3 surfLin = lerp(internalReflLin, skyReflLin + sunGlintLinFb * 0.45f, snellWindow) + punctualWaterLin;
        hdrFallback = firedodoApplyStockWaterFogStepLinear(surfLin, dist, rayDirZ, waterFogLin, kdUw, waterKs, waterE0, false);
    }
    else
    {
        float3 waterBodyLin = firedodoApplyStockWaterFogStepLinear(
            waterFogLin * 0.12f, waterColumnPath, rayDirZ, waterFogLin, kdAbove, waterKs, 0.0f, true);
        const float reflectionWeight = firedodoAboveWaterReflectionWeight(NdotV, fresnel * 0.94f, false);
        hdrFallback = lerp(waterBodyLin, skyReflLin, reflectionWeight) + sunGlintLinFb + punctualWaterLin;
        if (dist > 8.0f)
        {
            const float airFogDist = max(dist - 8.0f, 0.0f);
            float airFogFactor = saturate(1.0f - exp(-airFogDist * 0.0014f * clamp(uEepSkyHorizonAndHaze.w, 0.25f, 2.5f)));
            float3 airHazeLin = firedodoSrgbToLinearRgb(clamp(uEepSkyHorizonAndHaze.xyz, 0.0f, 5.0f)) * waterSkyHdrScale;
            hdrFallback = lerp(hdrFallback, airHazeLin, airFogFactor * 0.42f);
        }
    }
    float outWaterAlpha = isUnderwaterView
        ? clamp(lerp(0.55f, 0.995f, saturate(waterFogFactor * 0.85f + (1.0f - NdotV) * 0.75f)), 0.55f, 0.995f)
        : clamp(lerp(0.65f, 0.994f, saturate(waterFogFactor * 0.84f + fresnel * 0.68f)), 0.65f, 0.994f);
#ifdef FIREDODO_HDR_WORLD_RTV
#ifdef FIREDODO_SM66_BINDLESS
    if (uDxrPhase2Params.y > 0.5f && ((uPassModeAndFlags & 262144u) == 0u) && outWaterAlpha > 0.004f)
    {
        const uint waterTauQ = min(uint(-log(max(1.0f - saturate(outWaterAlpha), 1e-4f)) * 4096.0f + 0.5f), 40960u);
        if (waterTauQ > 0u)
        {
            RWTexture2D<uint> uOptDepth = ResourceDescriptorHeap[uSrvHeapFrameBase + 8223u];
            InterlockedAdd(uOptDepth[uint2(input.positionCS.xy)], waterTauQ);
        }
    }
#endif
    return float4(firedodoSanitizeHdrRgb(hdrFallback), outWaterAlpha);
#elif defined(FIREDODO_SDR_WORLD_RTV)
    return float4(firedodoSdrDecodeRgb(saturate(firedodoLinearToSrgbRgb(hdrFallback))), outWaterAlpha);
#else
    return float4(saturate(firedodoLinearToSrgbRgb(hdrFallback)), outWaterAlpha);
#endif
}

float4 PSUiOverlayMain(VSSkyOut input) : SV_Target0
{
    float4 ui = firedodoSampleAlbedoClamp(input.uv);
    if (uMaterialParams.x > 1.5f)
    {
        // The browser is already drawn under the transparent part of the login overlay.
        if (any(input.positionCS.xy < uTexCoordScaleBias.xy) || any(input.positionCS.xy >= uTexCoordScaleBias.zw))
            ui.a = 1.0f;
    }
    else if (uMaterialParams.x > 0.5f)
    {
        ui.a = 1.0f;
    }
    return ui;
}
)") + std::string(R"(
#ifdef FIREDODO_SM66_BINDLESS
// How the waves move the water, as far as the corners of a grid can show it: what is too short for them is averaged away
// and left to the pixels.
float3 firedodoSeaMoveOnGrid(float2 rest, uint level)
{
    Texture2DArray<float4> waves = ResourceDescriptorHeap[uSrvHeapFrameBase + 8192u];
    SamplerState waveSamp = SamplerDescriptorHeap[firedodoSamplerBankBase() + 11u];
    float2 uv0, uv1, uv2;
    firedodoSeaTiles(rest, uv0, uv1, uv2);
    float3 sum = waves.SampleLevel(waveSamp, float3(uv0, 0.0f), float(level)).xyz
               + waves.SampleLevel(waveSamp, float3(uv1, 1.0f), 1.5f + float(level)).xyz;
    if (level == 0u)
    {
        sum += waves.SampleLevel(waveSamp, float3(uv2, 2.0f), 3.5f).xyz;
    }
    const float3 moved = firedodoOceanMove(sum, uWaterSeaShape.xyz, uWaterSeaDirAndFoamShift.xy);
    return moved;
}
#endif

VS3DOut firedodoDisplaceWaterVertex(VS3DIn input)
{
    VS3DOut o = VSLitMeshMain(input);
    // Where this piece of water lies when nothing moves it. PSWaterMain looks up waves and foam there, so that they
    // stay on the crests and do not slide over them.
    o.uv = o.worldCamRel.xy + uCameraOriginAndTime.xy;
    o.color = float4(0.0f, 0.0f, 0.0f, 0.0f); // r = which of the grids, b = 1 on them and 0 on flat water
#ifdef FIREDODO_SM66_BINDLESS
    if (gDrawPackets[o.drawPktIdx].materialParams.x > 0.5f)
    {
        // Where two grids meet, their corners are worked out from the same numbers in the same way, so that they end up in
        // exactly the same place and nothing shows between them.
        const uint level = min(uint(input.uv.x + 0.5f), 2u);
        const float2 rest = firedodoSeaGridMiddle(level) + input.position.xy;
        o.uv = rest;
        o.color = float4(float(level), 0.0f, 1.0f, 0.0f);
        o.worldCamRel.xy = rest - uCameraOriginAndTime.xy;
        if (firedodoSeaIsUp() && uWaterDenseGridParams.w > 1e-3f)
        {
            // Towards its edge each grid turns into the next one, and the outermost into flat water.
            const float outwards = max(abs(input.position.x), abs(input.position.y)) / kFiredodoSeaGrid[level].y;
            float3 move = firedodoSeaMoveOnGrid(rest, level);
            if (level < 2u && outwards > 0.8f)
            {
                const float3 onNext = firedodoSeaMoveOnGrid(rest, level + 1u);
                move = (outwards > 0.9999f) ? onNext : lerp(move, onNext, smoothstep(0.8f, 1.0f, outwards));
            }
            else if (level == 2u)
            {
                move *= 1.0f - smoothstep(0.76f, 0.99f, outwards);
            }

            // Section 9E: Calm wave amplitude smoothly right beside camera lens to avoid harsh near-plane clip flicker.
            const float horizDist = length(o.worldCamRel.xy);
            move *= (abs(o.worldCamRel.z) < 2.0f) ? smoothstep(0.65f, 2.80f, horizDist) : 1.0f;

            // Shallow water: the waves die out towards the land (the resting and the moved place both count), and no
            // trough digs into the bottom.
            const float landZ = max(firedodoSeaLand(rest), firedodoSeaLand(rest + move.xy));
            const float depthM = o.worldCamRel.z + uCameraOriginAndTime.z - landZ;
            const float depthFade = firedodoOceanDepthFade(depthM, uWaterSeaShape.x);
            move *= depthFade;
            const float wakeH = firedodoSampleWakeWave(rest, false).x * smoothstep(0.02f, 0.35f, depthM);
            o.worldCamRel += float3(move.xy, max(move.z + wakeH, -max(0.0f, depthM - 0.24f)));
        }
        // The matrix of this pass, with the same jitter as everything else in the picture
        o.positionCS = mul(uUnjitteredViewProj, float4(o.worldCamRel, 1.0f));
        if ((uPassModeAndFlags & 262144u) != 0u &&
            dot(uPlanarMirrorPlaneAndActive.xyz, uPlanarMirrorPlaneAndActive.xyz) > 0.25f)
        {
            o.clipDist = dot(uPlanarMirrorPlaneAndActive.xyz, o.worldCamRel) + uPlanarMirrorPlaneAndActive.w + 0.002f;
        }
    }
#endif
    return o;
}
#ifdef FIREDODO_SM66_BINDLESS
VS3DOut VSLitMeshBindlessMain(VS3DIn input) { return VSLitMeshMain(input); }
VS3DOut VSWaterMain(VS3DIn input) { return firedodoDisplaceWaterVertex(input); }
VS3DOut VSWaterBindlessMain(VS3DIn input) { return firedodoDisplaceWaterVertex(input); }
float4 VSShadowBindlessMain(VSShadowPosOnlyIn input) : SV_Position { return VSShadowMain(input); }
VSShadowMaskOut VSShadowMaskBindlessMain(VS3DIn input) { return VSShadowMaskMain(input); }
void PSShadowMain(VSShadowMaskOut input) { PSShadowMaskMain(input); }
void PSShadowMaskBindlessMain(VSShadowMaskOut input) { PSShadowMaskMain(input); }
#if defined(FIREDODO_LIT_ZERO_WRITE) || defined(FIREDODO_PLANAR_MIRROR_OPAQUE)
[earlydepthstencil]
#endif
float4 PSLitOpaqueBindlessMain(VS3DOut input, bool isFrontFace : SV_IsFrontFace) : SV_Target0 { return PSLitOpaqueMain(input, isFrontFace); }
float4 PSLitMain(VS3DOut input, bool isFrontFace : SV_IsFrontFace) : SV_Target0 { return PSLitMeshMain(input, isFrontFace); }
#ifdef FIREDODO_LIT_ZERO_WRITE
[earlydepthstencil]
#endif
float4 PSLitMeshBindlessMain(VS3DOut input, bool isFrontFace : SV_IsFrontFace) : SV_Target0 { return PSLitMeshMain(input, isFrontFace); }
struct PSLitDualSrcOut
{
    float4 color : SV_Target0;
    float4 glow  : SV_Target1;
};
// Wildfire R159c/e: Dual-source alpha-blend pixel shader writes exact opacity in SV_Target0.a for RGB blending
// AND perceptual prim-glow mask in SV_Target1.a (blended via SrcBlendAlpha=SRC1_ALPHA, DestBlendAlpha=ONE)
// so SL POOL_ALPHA glowing lamps / fairy lights emit real prim-glow bloom while non-glowing glass leaves worldHdr.a untouched.
PSLitDualSrcOut PSLitAlphaDualSrcBindlessMain(VS3DOut input, bool isFrontFace : SV_IsFrontFace)
{
    float glowMask = 0.0f;
    PSLitDualSrcOut o;
    o.color = PSLitMeshCommonWithGlow(input, isFrontFace, true, glowMask);
    // SV_Target1.rgb is the share of the picture behind that is left (DestBlend=SRC1_COLOR): 1 - opacity, and for glass also what the pane takes away.
    const float opacity = saturate(o.color.a);
    const float3 lets = (1.0f - opacity) * gFiredodoGlassLetsThrough;
#ifdef FIREDODO_HDR_WORLD_RTV
    o.color.rgb = min(o.color.rgb + gFiredodoGlassFromBeside * ((1.0f - opacity) / max(opacity, 0.03f)), 65000.0f);
    o.glow = float4(lets, saturate(glowMask));
    // I16: Never stamp planar-mirror alpha into main-view unified optical depth buffer (UAV 8223u).
    if (uDxrPhase2Params.y > 0.5f && ((uPassModeAndFlags & 262144u) == 0u) && o.color.a > 0.004f)
    {
        const uint tauQ = min(uint(-log(max(1.0f - saturate(o.color.a), 1e-4f)) * 4096.0f + 0.5f), 40960u);
        if (tauQ > 0u)
        {
            RWTexture2D<uint> uOptDepth = ResourceDescriptorHeap[uSrvHeapFrameBase + 8223u];
            const uint2 optPx = uint2(input.positionCS.xy);
            // Skip serializing global UAV atomics once accumulated optical depth already exceeds tau=7.0
            // (transmittance < 0.0009, already 100% opaque in PSDxrHdrComposite and 255/255 in RR hint).
            if (uOptDepth[optPx] < 28672u)
            {
                InterlockedAdd(uOptDepth[optPx], tauQ);
            }
        }
    }
#else
    o.glow = float4(lets, 0.0f);
#endif
    return o;
}
// Paket J: Hardware Early-Z entry points for DepthWriteMask=ZERO alpha/WBOIT PSOs.
// Because firedodoRecordMipFeedback accesses a UAV (RWByteAddressBuffer), D3D12 hardware disables
// Early-Z/Hi-Z unless [earlydepthstencil] is declared. When DepthWriteMask=ZERO (and Stencil=OFF),
// early depth rejection is 100% mathematically identical even with clip()/discard, and restores
// hardware culling of occluded hair layers (Pass 6 Fringe behind Pass 5 Core), avatar bodies, and walls.
[earlydepthstencil]
PSLitDualSrcOut PSLitAlphaDualSrcEarlyZBindlessMain(VS3DOut input, bool isFrontFace : SV_IsFrontFace)
{
    return PSLitAlphaDualSrcBindlessMain(input, isFrontFace);
}
[earlydepthstencil]
PSLitDualSrcOut PSLitAlphaDualSrcEarlyZNoOptDepthBindlessMain(VS3DOut input, bool isFrontFace : SV_IsFrontFace)
{
    float glowMask = 0.0f;
    PSLitDualSrcOut o;
    o.color = PSLitMeshCommonWithGlow(input, isFrontFace, true, glowMask);
#ifdef FIREDODO_HDR_WORLD_RTV
    o.glow = float4(0.0f, 0.0f, 0.0f, saturate(glowMask));
#else
    o.glow = float4(0.0f, 0.0f, 0.0f, 0.0f);
#endif
    return o;
}
[earlydepthstencil]
float4 PSLitAlphaSingleSrcEarlyZBindlessMain(VS3DOut input, bool isFrontFace : SV_IsFrontFace) : SV_Target0
{
    return PSLitMeshMain(input, isFrontFace);
}
// Paket J: Lightweight zero-UAV, zero-lighting depth-only pixel shader for Pass 5 Rigged Hair Core
// (RenderTargetWriteMask=0, DepthWriteMask=ALL, cutoff=0.97f). Drops uber-shader register pressure
// and removes the static mip-feedback UAV reference so hardware Hi-Z pre-rejection stays active.
float4 PSRiggedAlphaCoreDepthBindlessMain(VS3DOut input) : SV_Target0
{
    gFiredodoActiveDrawPacketIndex = input.drawPktIdx;
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    if (firedodoGetDebugAlphaMetaFlags() == 0u)
    {
        firedodoApplyBayerDitherClip(input.positionCS.xy, (input.lodDitherBits != 0u) ? input.lodDitherBits : pkt.metaPacked.y);
    }
    firedodoApplyPassWaterClip(input.worldCamRel);
    firedodoApplyPassPlanarMirrorClip(input.worldCamRel);
    uint matFlags = 0u;
    float alphaCutoff = 0.0f;
    bindlessResolveFlagsAndCutoff(pkt, matFlags, alphaCutoff);
    const float2 baseUv = ((matFlags & 2048u) != 0u) ? (input.uv * pkt.texCoordScaleBias.xy) : input.uv;
    const float4 texColor = firedodoSampleAlbedoGrad(baseUv, ddx(baseUv), ddy(baseUv));
    const float baseAlpha = texColor.a * input.color.a * uBaseColorFactor.a;
    if ((matFlags & 16384u) != 0u)
    {
        const float threshold = firedodoHashedAlphaThreshold(input.worldCamRel, uCameraOriginAndTime.xyz, (uint)uWaveDVisualParams.w);
        clip(baseAlpha - threshold);
    }
    else
    {
        clip(baseAlpha - alphaCutoff);
    }
    return float4(0.0f, 0.0f, 0.0f, 0.0f);
}
// Bindless water always runs with DepthWriteMask=ZERO and Stencil=OFF; declare [earlydepthstencil]
// so UAV writes (uOptDepth / uWaterRtSurf / uWaterRtPrev) never disable hardware Early-Z/Hi-Z
// culling of occluded region water hidden beneath terrain, floors, buildings, and avatars.
[earlydepthstencil]
float4 PSWaterBindlessMain(VS3DOut input) : SV_Target0 { return PSWaterMain(input); }

struct PSWboitOut
{
    float4 accum  : SV_Target0;
    float  reveal : SV_Target1;
};

// Paket J: WBOIT always runs with DepthWriteMask=ZERO and a read-only DSV; declare [earlydepthstencil]
// so the mip-feedback UAV write never disables hardware Early-Z rejection against opaque geometry.
[earlydepthstencil]
PSWboitOut PSWboitBindlessMain(VS3DOut input, bool isFrontFace : SV_IsFrontFace)
{
    const float4 lit = PSLitMeshMain(input, isFrontFace);
    const float alpha = saturate(lit.a);
    if (alpha <= 1e-4f)
    {
        discard;
    }
    const float z = max(length(input.worldCamRel), 1e-3f);
    // Preserve depth separation at portrait close-up range (0.15..1.5 m) without saturating at 3e3.
    const float depthW = clamp(40.0f / pow(z + 0.22f, 2.5f), 1e-2f, 3e3f);
    const float w = clamp(alpha * depthW, 1e-2f, 3e3f);
    const float3 finiteRgb = all(isfinite(lit.rgb)) ? lit.rgb : float3(0.0f, 0.0f, 0.0f);
    const float3 safeRgb = clamp(max(finiteRgb, float3(0.0f, 0.0f, 0.0f)), float3(0.0f, 0.0f, 0.0f), float3(65000.0f, 65000.0f, 65000.0f));
    PSWboitOut wboitOut;
    wboitOut.accum = float4(safeRgb * alpha * w, alpha * w);
    wboitOut.reveal = alpha;
    return wboitOut;
}
)") + std::string(R"(
// Exact Per-Pixel Linked-List (PPLL / A-Buffer) OIT gather for close-up rigged avatar alpha.
// Paired with Pass 5 Depth-Only Opaque Core prepass (alpha >= 0.97) + [earlydepthstencil] so hidden
// layers behind solid hair strands cull in hardware before allocating a node. Overflow fragments
// beyond ppllMaxNodes seamlessly fall through into the bound WBOIT MRTs so zero fragments drop.
[earlydepthstencil]
PSWboitOut PSPpllGatherBindlessMain(VS3DOut input, bool isFrontFace : SV_IsFrontFace)
{
    const float4 lit = PSLitMeshMain(input, isFrontFace);
    const float alpha = saturate(lit.a);
    // Skip invisible <1/255 alpha-card border margins (matching Pass 6 fringe 0.004f cutoff)
    // before atomic PPLL allocation so dense close-up hair cards never waste millions of nodes.
    if (alpha < 0.004f)
    {
        discard;
    }
    const float3 finiteRgb = all(isfinite(lit.rgb)) ? lit.rgb : float3(0.0f, 0.0f, 0.0f);
    const float3 safeRgb = clamp(max(finiteRgb, float3(0.0f, 0.0f, 0.0f)), float3(0.0f, 0.0f, 0.0f), float3(65000.0f, 65000.0f, 65000.0f));

    const uint ppllBaseSlot = uMipFeedbackParams.z;
    const uint ppllMaxNodes = uMipFeedbackParams.w;
    if (ppllBaseSlot != 0u && ppllMaxNodes != 0u)
    {
        RWTexture2D<uint> gPpllHead = ResourceDescriptorHeap[ppllBaseSlot];
        RWStructuredBuffer<uint4> gPpllNodes = ResourceDescriptorHeap[ppllBaseSlot + 1u];
        // Helper-lane-safe SM 6.6 wave coalescing: 1 InterlockedAdd per 32-lane wave instead of 32
        // cuts L2 global counter contention on gPpllNodes[0].x by up to 32x on close-up rigged hair
        // and skips global atomic traffic once the node pool is full.
        const bool wantNode = !IsHelperLane() && (gPpllNodes[0].x < ppllMaxNodes);
        const uint waveNeed = WaveActiveCountBits(wantNode);
        uint rawIdx = ppllMaxNodes;
        if (waveNeed > 0u)
        {
            const uint laneOff = WavePrefixCountBits(wantNode);
            uint leaderBase = 0u;
            if (wantNode && laneOff == 0u)
            {
                InterlockedAdd(gPpllNodes[0].x, waveNeed, leaderBase);
            }
            const uint waveBase = WaveActiveMax(leaderBase);
            if (wantNode)
            {
                rawIdx = waveBase + laneOff;
            }
        }
        if (rawIdx < ppllMaxNodes)
        {
            const uint nodeIdx = rawIdx + 1u;
            const uint2 px = uint2(input.positionCS.xy);
            uint oldHead = 0u;
            InterlockedExchange(gPpllHead[px], nodeIdx, oldHead);
            const uint rgHalf = (f32tof16(safeRgb.r) & 0xFFFFu) | ((f32tof16(safeRgb.g) & 0xFFFFu) << 16u);
            const uint baHalf = (f32tof16(safeRgb.b) & 0xFFFFu) | ((f32tof16(alpha) & 0xFFFFu) << 16u);
            gPpllNodes[nodeIdx] = uint4(rgHalf, baHalf, asuint(input.positionCS.z), oldHead);
            discard;
        }
    }

    const float z = max(length(input.worldCamRel), 1e-3f);
    const float depthW = clamp(40.0f / pow(z + 0.22f, 2.5f), 1e-2f, 3e3f);
    const float w = clamp(alpha * depthW, 1e-2f, 3e3f);
    PSWboitOut wboitOut;
    wboitOut.accum = float4(safeRgb * alpha * w, alpha * w);
    wboitOut.reveal = alpha;
    return wboitOut;
}
#endif
)");
        return kNativeCutover3DAndSkyHlsl.c_str();
    }

} // namespace firedodo_d3d12_cutover
