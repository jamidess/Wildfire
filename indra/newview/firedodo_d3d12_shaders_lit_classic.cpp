// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_shaders_lit_classic.cpp
 * @brief Classic native D3D12 3D lit and sky HLSL sources (split from firedodo_d3d12_shaders.cpp in M6a)
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_cutover_internal.h"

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
    float4 uWaterWaveSpectralParams;
    float4 uWaterWaveMotionParams;
    float4 uWaterGlintAndFftParams;
    float4 uWaterFoamSimParams;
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
StructuredBuffer<float4>                gPrevSkinnedPos : register(t1, space1);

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

float4 firedodoSampleAlbedoGrad(float2 uv, float2 ddxUv, float2 ddyUv)
{
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    Texture2D<float4> tex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(pkt.srvHeapIndices.x, 32767u))];
    SamplerState samp = SamplerDescriptorHeap[NonUniformResourceIndex(firedodoSamplerBankBase() + (pkt.metaPacked.x & 7u))];
    return tex.SampleGrad(samp, uv, ddxUv, ddyUv);
}

float4 firedodoSampleAlbedoBias(float2 uv, float mipBias)
{
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    Texture2D<float4> tex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(pkt.srvHeapIndices.x, 32767u))];
    SamplerState samp = SamplerDescriptorHeap[NonUniformResourceIndex(firedodoSamplerBankBase() + (pkt.metaPacked.x & 7u))];
    return tex.SampleBias(samp, uv, mipBias);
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
    return tex.SampleGrad(samp, uv, ddxUv, ddyUv);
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
    return tex.SampleGrad(samp, uv, ddxUv, ddyUv);
}

float4 firedodoSampleEmissiveWrap(float2 uv, float2 ddxUv, float2 ddyUv)
{
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    Texture2D<float4> tex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(pkt.srvHeapIndices.w, 32767u))];
    SamplerState samp = SamplerDescriptorHeap[NonUniformResourceIndex(firedodoSamplerBankBase() + ((pkt.metaPacked.x >> 24u) & 7u))];
    return tex.SampleGrad(samp, uv, ddxUv, ddyUv);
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
    const float2 dimF = float2(float(texW), float(texH));
    const float2 dxTex = ddxUv * dimF;
    const float2 dyTex = ddyUv * dimF;
    const float maxRhoSq = max(dot(dxTex, dxTex), dot(dyTex, dyTex));
    const float lodF = 0.5f * log2(max(maxRhoSq, 1e-8f));
    const uint lodUint = uint(clamp(floor(max(lodF, 0.0f) + 0.5f), 0.0f, 15.0f));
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

float firedodoComputeCoplanarOpaqueOverlayWeight(float2 svPosXy, float3 fragWorldCamRel, out float outShadowOverlayW)
{
    outShadowOverlayW = 0.0f;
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
    opaqueDepthTex.GetDimensions(dw, dh);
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
    const float4 h = mul(uMainInvViewProj, float4(ndc, rawD, 1.0f));
    if (!isfinite(h.w) || abs(h.w) <= 1e-7f)
    {
        return 0.0f;
    }
    const float3 opaquePosCamRel = h.xyz / h.w;
    const float sep = length(opaquePosCamRel - fragWorldCamRel);
    outShadowOverlayW = 1.0f - smoothstep(0.020f, 0.140f, sep);
    return 1.0f - smoothstep(0.004f, 0.010f, sep);
}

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
    float4 uWaterWaveSpectralParams;
    float4 uWaterWaveMotionParams;
    float4 uWaterGlintAndFftParams;
    float4 uWaterFoamSimParams;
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
float firedodoComputeCoplanarOpaqueOverlayWeight(float2 svPosXy, float3 fragWorldCamRel, out float outShadowOverlayW) { outShadowOverlayW = 0.0f; return 0.0f; }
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

float firedodoHashedAlphaThreshold(float3 worldPos, uint frameIndex)
{
    const float3 fw = fwidth(worldPos);
    const float maxDeriv = max(max(fw.x, max(fw.y, fw.z)), 1e-6f);
    const float pixScale = clamp(1.0f / maxDeriv, 1.0f, 1048576.0f);
    const float log2Scale = log2(pixScale);
    const float2 pixScales = float2(exp2(floor(log2Scale)), exp2(ceil(log2Scale)));
    const float2 hashPair = float2(
        firedodoHash3d(int3(floor(pixScales.x * worldPos))),
        firedodoHash3d(int3(floor(pixScales.y * worldPos))));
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

float2 firedodoCausticsHash2(float2 p)
{
    const float3 p3 = frac(float3(p.xyx) * float3(0.1031f, 0.1030f, 0.0973f));
    const float d = dot(p3, p3.yzx + 33.33f);
    return frac((p3.xx + p3.yz) * (p3.zy + d));
}

float firedodoCausticsVoronoiOctave(float2 uv, float timeSec, float speedScale)
{
    const float2 cell = floor(uv);
    const float2 f = frac(uv);
    float f1 = 8.0f;
    float f2 = 8.0f;
    [unroll]
    for (int y = -1; y <= 1; ++y)
    {
        [unroll]
        for (int x = -1; x <= 1; ++x)
        {
            const float2 g = float2(float(x), float(y));
            const float2 o = firedodoCausticsHash2(cell + g);
            const float2 phase = 0.5f + 0.42f * sin(timeSec * speedScale + 6.2831853f * o);
            const float2 r = g + phase - f;
            const float dSq = dot(r, r);
            if (dSq < f1)
            {
                f2 = f1;
                f1 = dSq;
            }
            else if (dSq < f2)
            {
                f2 = dSq;
            }
        }
    }
    const float edge = saturate(1.0f - (sqrt(f2) - sqrt(f1)));
    return pow(edge, 3.0f) * 1.15f + pow(edge, 1.45f) * 0.14f;
}

float3 firedodoEvalWaterCausticsLinear(float3 worldPos, float waterZ, bool isCameraUnderwater, float sunShadowVis)
{
    if ((uPunctualAndWaveBCounts.w & 32768u) == 0u)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float intensity = clamp(uWaterCausticsAndShadowDetailParams.x, 0.0f, 2.5f);
    const float safeShadowVis = saturate(sunShadowVis);
    if (intensity <= 1e-4f || safeShadowVis <= 1e-4f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float waterDepth = waterZ - worldPos.z;
    if (waterDepth <= 0.005f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    float depthCutoffFade = 1.0f;
    if (!isCameraUnderwater)
    {
        if (waterDepth >= 7.0f)
        {
            return float3(0.0f, 0.0f, 0.0f);
        }
        depthCutoffFade = smoothstep(7.0f, 5.2f, waterDepth);
    }
    const float rawSunLenSq = dot(uSunDirAndIntensity.xyz, uSunDirAndIntensity.xyz);
    const float3 sunDir = (rawSunLenSq > 1e-6f)
        ? (uSunDirAndIntensity.xyz * rsqrt(rawSunLenSq))
        : float3(0.0f, 0.0f, 1.0f);
    // R78 (A9): Gate caustics cleanly by true sun elevation and live EEP sunlight so night and
    // shadowed seabeds under docks/bridges do not glow with artificial caustics.
    const float sunElev = smoothstep(0.02f, 0.35f, sunDir.z);
    const float3 sunTint = clamp(uEepRawSunlightAndDensityMult.xyz, float3(0.0f, 0.0f, 0.0f), float3(2.0f, 2.0f, 2.0f));
    if (sunElev <= 1e-4f || max(sunTint.r, max(sunTint.g, sunTint.b)) <= 1e-4f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float3 incRay = normalize(float3(-sunDir.x, -sunDir.y, -max(abs(sunDir.z), 0.22f)));
    const float3 refrRay = refract(incRay, float3(0.0f, 0.0f, 1.0f), 0.7501875f);
    const float2 surfXY = worldPos.xy - refrRay.xy * (waterDepth / max(-refrRay.z, 0.25f));
    const float2 dispOffset = refrRay.xy * (0.020f * min(waterDepth, 6.0f));
    const float t = uCameraOriginAndTime.w;

    float3 pattern = float3(0.0f, 0.0f, 0.0f);
    pattern.r = 0.65f * firedodoCausticsVoronoiOctave((surfXY + dispOffset) * 2.65f, t, 1.35f)
              + 0.35f * firedodoCausticsVoronoiOctave((surfXY + dispOffset) * 4.85f + float2(7.3f, 3.1f), -t, 1.95f);
    pattern.g = 0.65f * firedodoCausticsVoronoiOctave(surfXY * 2.65f, t, 1.35f)
              + 0.35f * firedodoCausticsVoronoiOctave(surfXY * 4.85f + float2(7.3f, 3.1f), -t, 1.95f);
    pattern.b = 0.65f * firedodoCausticsVoronoiOctave((surfXY - dispOffset) * 2.65f, t, 1.35f)
              + 0.35f * firedodoCausticsVoronoiOctave((surfXY - dispOffset) * 4.85f + float2(7.3f, 3.1f), -t, 1.95f);

    const float shallowRamp = smoothstep(0.02f, 0.45f, waterDepth);
    const float3 absorption = exp(-float3(0.28f, 0.10f, 0.045f) * min(waterDepth, 18.0f));
    return pattern * absorption * sunTint * (shallowRamp * depthCutoffFade * sunElev * safeShadowVis * intensity * 0.55f);
}
)") + std::string(R"(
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
    const float effStrength = clamp(strength * (eepHasClouds ? (1.0f + enhStr * 0.35f) : 1.0f), 0.0f, 1.0f);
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
        const float maxDark = clamp(effStrength * saturate(uWeatherCloudMapParams.w) * 0.78f, 0.0f, 0.78f);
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
    const float2 u = f * f * (3.0f - 2.0f * f);
    const float a = firedodoWeatherHash21(i);
    const float b = firedodoWeatherHash21(i + float2(1.0f, 0.0f));
    const float c = firedodoWeatherHash21(i + float2(0.0f, 1.0f));
    const float d = firedodoWeatherHash21(i + float2(1.0f, 1.0f));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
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
        const float2 center = float2(0.30f + 0.40f * h1, 0.30f + 0.40f * h2);
        const float2 d = f - center;
        const float r = length(d);
        const float ringR = age * 0.27f;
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
    const float smoothExp = saturate(visSum * (1.0f / 9.4f));
    const float2 edgeD = min(sUv, 1.0f - sUv);
    const float boxW = saturate(min(edgeD.x, edgeD.y) * 14.0f);
    return lerp(1.0f, smoothExp, boxW);
#else
    return 1.0f;
#endif
}
)") + std::string(R"(
void firedodoApplyWeatherSurfacePbr(
    float3 worldPos,
    float camDist,
    bool isRiggedAvatar,
    bool isExplicitMirror,
    bool useLinearAlbedo,
    float metallic,
    inout float3 ioAlbedo,
    inout float ioRoughness,
    inout float3 ioN,
    out float outWetFactor)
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
    const float shelterExp = firedodoEvalWeatherShelterExposure(worldPos);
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

    const float rawWet = saturate(uWeatherSurfaceParams.x) * shelterExp * frontWake;
    if (rawWet > 0.004f)
    {
        if (isRiggedAvatar)
        {
            const float avUpBias = smoothstep(-0.22f, 0.32f, ioN.z) * lerp(0.70f, 1.0f, saturate(ioN.z));
            const float avWet = rawWet * avUpBias;
            outWetFactor = avWet * 0.90f;
            ioAlbedo *= lerp(1.0f, 0.68f, avWet * (1.0f - metallic) * saturate(ioRoughness * 1.15f + 0.15f));
            ioRoughness = lerp(ioRoughness, max(0.11f, ioRoughness * 0.36f), avWet * 0.92f);
            const float avRainRate = saturate(uWeatherSurfaceParams.z) * frontActiveRain * shelterExp;
            if (avRainRate > 0.02f && camDist < 22.0f && abs(ioN.z) < 0.88f)
            {
                const float beadFade = saturate(1.0f - camDist * (1.0f / 22.0f)) * avRainRate * avWet;
                const float2 streakCoord = float2((worldPos.x + worldPos.y) * 14.0f, worldPos.z * 5.5f + uWeatherWaterAndWaveParams.w * 2.2f);
                const float beadN = firedodoWeatherNoise2D(streakCoord) - 0.5f;
                const float beadSlope = beadN * beadFade * 0.065f;
                ioN = normalize(ioN + float3(beadSlope, -beadSlope * 0.7f, beadSlope * 0.4f));
            }
        }
        else
        {
            const float upBias = smoothstep(-0.15f, 0.30f, ioN.z) * lerp(0.58f, 1.0f, saturate(ioN.z));
            const float surfWet = rawWet * upBias;
            outWetFactor = surfWet;
            const float porousDark = lerp(1.0f, 0.46f, surfWet * (1.0f - metallic) * saturate(ioRoughness * 1.45f));
            ioAlbedo *= porousDark;
            ioRoughness = lerp(ioRoughness, max(0.06f, ioRoughness * 0.24f), surfWet);

            if (ioN.z > 0.72f && surfWet > 0.15f)
            {
                const float puddleN = 0.65f * firedodoWeatherNoise2D(worldPos.xy * 0.14f) +
                                      0.35f * firedodoWeatherNoise2D(worldPos.xy * 0.42f);
                const float puddleMask = smoothstep(0.72f, 0.90f, ioN.z) *
                                         smoothstep(0.56f - surfWet * 0.28f, 0.76f - surfWet * 0.22f, puddleN) *
                                         smoothstep(0.16f, 0.55f, surfWet);
                if (puddleMask > 0.01f)
                {
                    ioN = normalize(lerp(ioN, float3(0.0f, 0.0f, 1.0f), puddleMask * 0.85f));
                    ioRoughness = lerp(ioRoughness, 0.045f, puddleMask);
                }
                const float rainRate = saturate(uWeatherSurfaceParams.z) * frontActiveRain * shelterExp;
                if (rainRate > 0.02f && camDist < 42.0f)
                {
                    const float ripDistFade = saturate(1.0f - camDist * (1.0f / 42.0f));
                    const float ripWeight = ripDistFade * rainRate * max(puddleMask, smoothstep(0.78f, 0.94f, ioN.z) * surfWet * 0.42f);
                    const float2 ripSlope = firedodoWeatherSurfRainRipples(worldPos.xy, uWeatherWaterAndWaveParams.w, ripWeight);
                    ioN = normalize(ioN + float3(ripSlope.x, ripSlope.y, 0.0f));
                }
            }
        }
    }

    const float rawSnow = saturate(uWeatherSurfaceParams.y) * shelterExp * frontWake;
    if (rawSnow > 0.004f)
    {
        const float3 snowCol = useLinearAlbedo ? float3(0.76f, 0.80f, 0.86f) : float3(0.88f, 0.90f, 0.94f);
        if (isRiggedAvatar)
        {
            const float2 avCoord = worldPos.xy * 1.45f + float2(worldPos.z * 0.90f, -worldPos.z * 0.70f);
            const float avSnowN = 0.62f * firedodoWeatherNoise2D(avCoord) +
                                  0.38f * firedodoWeatherNoise2D(avCoord * 2.6f + float2(4.3f, -2.7f));
            const float avAngleThresh = lerp(0.66f, 0.36f, rawSnow);
            const float avSnowMask = saturate(((ioN.z - avAngleThresh) * 3.1f + (avSnowN - 0.5f) * 0.44f) *
                                              smoothstep(0.03f, 0.32f, rawSnow));
            const float avSnow = avSnowMask * rawSnow * 0.72f;
            if (avSnow > 0.004f)
            {
                ioAlbedo = lerp(ioAlbedo, snowCol, avSnow);
                ioN = normalize(lerp(ioN, float3(0.0f, 0.0f, 1.0f), avSnow * 0.25f));
                const float avGlintDist = saturate(1.0f - camDist * (1.0f / 16.0f));
                const float avGlint = step(0.955f, firedodoWeatherHash21(floor(avCoord * 16.0f))) * avGlintDist;
                ioRoughness = lerp(ioRoughness, lerp(0.58f, 0.20f, avGlint), avSnow);
            }
        }
        else
        {
            const float snowNoise = 0.65f * firedodoWeatherNoise2D(worldPos.xy * 0.18f + float2(3.7f, -1.9f)) +
                                    0.35f * firedodoWeatherNoise2D(worldPos.xy * 0.85f);
            const float angleThresh = lerp(0.72f, 0.28f, rawSnow);
            const float snowFactor = saturate(((ioN.z - angleThresh) * 3.4f + (snowNoise - 0.5f) * 0.55f) *
                                              smoothstep(0.02f, 0.35f, rawSnow)) * rawSnow;
            if (snowFactor > 0.004f)
            {
                ioAlbedo = lerp(ioAlbedo, snowCol, snowFactor);
                ioN = normalize(lerp(ioN, float3(0.0f, 0.0f, 1.0f), snowFactor * 0.45f));
                const float glintDist = saturate(1.0f - camDist * (1.0f / 24.0f));
                const float glint = step(0.965f, firedodoWeatherHash21(floor(worldPos.xy * 18.0f))) * glintDist;
                ioRoughness = lerp(ioRoughness, lerp(0.54f, 0.16f, glint), snowFactor);
            }
        }
    }
}
)") + std::string(R"(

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
    bool isAvatarOrRigged)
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

    const float r = diffuseLin.r;
    const float g = diffuseLin.g;
    const float b = diffuseLin.b;
    const float roughnessFactor = saturate((0.88f - roughness) / 0.22f);
    // R81 (B12): Material/pool-driven SSS — supports all human skin tones (fair, tan, deep brown) on
    // rigged non-hair surfaces without misclassifying walls, and drives foliage strictly via real
    // foliage cutout/card flags (supporting green, autumn, and blossom leaves without false green walls).
    const float notCoolBlueCloth = saturate(1.0f - saturate((b - max(r, g) - 0.03f) / 0.08f));
    const float skinWarmBias = saturate((r - b + 0.04f) / 0.12f) * notCoolBlueCloth;
    float skinWeight = isAvatarOrRigged
        ? (lerp(0.35f, 1.0f, skinWarmBias) * roughnessFactor * nonMetal)
        : 0.0f;

    const float foliageWeight = (!isAvatarOrRigged && isFoliageCardHint) ? nonMetal : 0.0f;
    skinWeight = saturate(skinWeight - foliageWeight * 2.0f);
    if (skinWeight <= 0.01f && foliageWeight <= 0.01f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }

    float3 sssOut = float3(0.0f, 0.0f, 0.0f);
    const float NdotL = dot(N, L);
    const float NdotV = saturate(dot(N, V));

    if (skinWeight > 0.01f && skinIntensity > 1e-3f)
    {
        const float3 skinAbsorbTint = float3(1.0f, 0.65f, 0.45f);
        const float wrap = 0.35f;
        const float wrappedDiff = max(0.0f, (NdotL + wrap) / (1.0f + wrap));
        const float directDiff = max(0.0f, NdotL);
        const float terminatorBand = max(0.0f, wrappedDiff - directDiff);
        const float shadowSupport = litShadow;
        const float3 skinTerminator = terminatorBand * skinAbsorbTint * diffuseLin * sunlitLin * shadowSupport * 0.55f;

        const float rim = pow(1.0f - NdotV, 1.8f);
        const float3 hTrans = normalize(L + N * 0.35f);
        const float transDot = saturate(dot(V, -hTrans));
        const float backscatter = pow(transDot, 3.2f) * rim * 0.75f;
        const float backFacing = saturate((0.30f - NdotL) / 0.60f);
        const float3 skinBackscatter = backscatter * backFacing * skinAbsorbTint * diffuseLin * sunlitLin * litShadow * 0.45f;
        sssOut += (skinTerminator + skinBackscatter) * (skinWeight * skinIntensity);
    }

    if (foliageWeight > 0.01f && foliageIntensity > 1e-3f)
    {
        const float3 foliageAbsorbTint = float3(0.45f, 0.90f, 0.25f);
        const float3 hLeaf = normalize(L + N * 0.25f);
        const float fTransDot = saturate(dot(V, -hLeaf));
        const float fBackscatter = pow(fTransDot, 3.5f) * 0.85f;
        const float fWrap = max(0.0f, (-NdotL + 0.30f) / 1.30f);
        const float fBackFacing = saturate((0.30f - NdotL) / 0.60f);
        const float fTrans = fBackscatter * 0.70f + fWrap * fTransDot * 0.20f;
        const float3 foliageTransmission =
            fTrans * fBackFacing * foliageAbsorbTint * diffuseLin * sunlitLin * litShadow * 0.65f;
        sssOut += foliageTransmission * (foliageWeight * foliageIntensity);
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
        float legFres = 1.0f - NdotV;
        legFres = min(legFres * legFres + envMask, 1.0f);
        float3 reflectedColor = legacyEnvRad * (envMask * legFres * bpSpecAo * envShadowAtten);
        lit = lerp(lit, reflectedColor * 0.5f, envMask);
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

void firedodoApplyPassWaterClip(float3 worldCamRel)
{
#ifdef FIREDODO_SM66_BINDLESS
    const uint waterClipMode = (uPassModeAndFlags >> 12u) & 3u;
    if (waterClipMode != 0u)
    {
        const float3 fragWorldPos = worldCamRel + uCameraOriginAndTime.xyz;
        const float regionWaterZ = firedodoResolveWaterHeightAtWorldXY(fragWorldPos.xy);
        if (waterClipMode == 1u)
        {
            clip((regionWaterZ + 0.015f) - fragWorldPos.z);
        }
        else if (waterClipMode == 2u)
        {
            clip(fragWorldPos.z - (regionWaterZ - 0.015f));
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
    const precise float3 worldPos = firedodoWorldPosCamRel(pkt, localPos4);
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
#endif
    const float2 shadowUvDx = ddx(input.uv);
    const float2 shadowUvDy = ddy(input.uv);
    const float2 shadowTexDims = firedodoGetAlbedoDimensions();
    const float2 shadowDxTex = shadowUvDx * shadowTexDims;
    const float2 shadowDyTex = shadowUvDy * shadowTexDims;
    const float estShadowMip = 0.5f * log2(max(max(dot(shadowDxTex, shadowDxTex), dot(shadowDyTex, shadowDyTex)), 1e-8f));
#ifdef FIREDODO_SM66_BINDLESS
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
    const float coarseShadowRelax = ((shadowMatFlags & 128u) == 0u) ? saturate((estShadowMip - 0.75f) * 0.35f) : 0.0f;
    const float foliageShadowMipBias = lerp(-1.5f, 0.25f, saturate((estShadowMip - 1.5f) * 0.45f));
    const uint ditherCov255 = (pkt.metaPacked.y >> 23u) & 0xFFu;
    const bool bayerActive = (ditherCov255 >= 1u && ditherCov255 <= 254u);
    if (bayerActive && shadowCutoffIn <= 0.0f && !usesAuthoredPbrMask(shadowMatFlags) && (shadowMatFlags & (16u | 256u | 512u)) == 0u)
    {
        return;
    }
    if (usesAuthoredPbrMask(shadowMatFlags))
    {
        float authoredSampleAlpha = ((shadowMatFlags & 128u) != 0u)
            ? firedodoSampleAlbedoBias(input.uv, 0.5f).a
            : firedodoSampleAlbedoBias(input.uv, foliageShadowMipBias).a;
        precise float authoredAlpha = authoredSampleAlpha * pkt.baseColorFactor.a;
        const float authoredCutoff = (shadowCutoffIn >= 0.02f)
            ? lerp(shadowCutoffIn, min(shadowCutoffIn, max(0.28f, shadowCutoffIn * 0.60f)), coarseShadowRelax)
            : shadowCutoffIn;
        if (authoredAlpha < authoredCutoff) discard;
        return;
    }
    float sampledAlpha = ((shadowMatFlags & 128u) != 0u)
        ? firedodoSampleAlbedoBias(input.uv, 0.5f).a
        : firedodoSampleAlbedoBias(input.uv, foliageShadowMipBias).a;
    float alpha = sampledAlpha * input.vertAlpha * pkt.baseColorFactor.a;
    float cutoff = (shadowCutoffIn > 0.02f)
        ? lerp(shadowCutoffIn, min(shadowCutoffIn, max(0.28f, shadowCutoffIn * 0.60f)), coarseShadowRelax)
        : 0.25f;
    clip(alpha - cutoff);
#else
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
        precise float authoredAlpha = authoredSampleAlpha * uBaseColorFactor.a;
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
    uint resolvedDrawPktIdx = uDrawPacketIndex + input.instanceId;
    const bool isProxyMergedMat = ((gDrawPackets[resolvedDrawPktIdx].metaPacked.w & 0x80000000u) != 0u);
    if (isProxyMergedMat)
    {
        const uint matOff =
            (uint)(input.color.r * 255.0f + 0.5f) |
            ((uint)(input.color.g * 255.0f + 0.5f) << 8u);
        resolvedDrawPktIdx = uDrawPacketIndex + matOff;
    }
    gFiredodoActiveDrawPacketIndex = resolvedDrawPktIdx;
    o.drawPktIdx = gFiredodoActiveDrawPacketIndex;
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    const uint passMode = (uPassModeAndFlags & 0xFFu);
    uint matFlags = 0u;
    float effAlphaCutoff = 0.0f;
    bindlessResolveFlagsAndCutoff(pkt, matFlags, effAlphaCutoff);

    precise float4 localPos4 = float4(input.position, 1.0f);
    precise float3 worldPos = firedodoWorldPosCamRel(pkt, localPos4);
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
        o.shadowPosCS = float3(0.0f, 0.0f, 0.0f);
        return o;
    }
    float3 nWS = float3(
        dot(pkt.worldRow0.xyz, input.normal),
        dot(pkt.worldRow1.xyz, input.normal),
        dot(pkt.worldRow2.xyz, input.normal));
    o.normalWS = nWS * rsqrt(max(dot(nWS, nWS), 1e-10f));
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
    // R79 (B5): World-meter texel-scaled depth bias eliminates 21-51cm C0 Peter-Panning.
    const float cBiasNorm = (cascadeIdx == 0) ? 1.0f
        : ((cascadeIdx == 1) ? 0.45f : ((cascadeIdx == 2) ? 0.44f : 0.40f));
    const float biasMeters = texelMeters * (0.75f + 1.50f * saturate(1.0f - NdotL)) + 0.004f;
    const float baseBiasNdc = clamp(biasMeters * zScaleNdcPerMeter, 0.00002f, 0.0025f);
    float bias = baseBiasNdc + extraReceiverBias * cBiasNorm;
#ifdef FIREDODO_SM66_BINDLESS
    if ((uPassModeAndFlags & 262144u) != 0u)
    {
        const float mirPcf = firedodoSampleShadowBilinearCmp(shadowUv, shadowDim, cascadeIdx, proj.z - bias);
        return lerp(1.0f, mirPcf, shadowStrength);
    }
#endif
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
                float blockerSum = 0.0f;
                float blockerCnt = 0.0f;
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
    const float refZ = proj.z - bias;
#ifdef FIREDODO_SM66_BINDLESS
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

float computeDirectionalShadowFactorCsm(
    float3 worldCamRel,
    float3 baseOffsetWS,
    float3 legacyProj,
    float NdotL,
    float extraReceiverBias = 0.0f,
    float2 screenPosXy = float2(0.0f, 0.0f),
    bool allowScreenShadowMask = false)
{
    if (uShadowParams.x < 0.5f)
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
    const float offsetScales[4] = { 0.85f, 1.15f, 2.40f, 4.00f };
    const float cascadeExtraBiases[4] = { 0.0f, 0.00016f, 0.00055f, 0.00110f };
    float3 csmProjs[4];
    float  csmMaxHalf[4];
    bool   csmValid[4];
    [unroll]
    for (int ci = 0; ci < 4; ++ci)
    {
        float3 samplePos = worldCamRel + baseOffsetWS * offsetScales[ci];
        float3 pr = mul((float3x4)uCsmViewProj[ci], float4(samplePos, 1.0f));
        float2 uv = float2(pr.x * 0.5f + 0.5f, 0.5f - pr.y * 0.5f);
        float mh = max(abs(uv.x - 0.5f), abs(uv.y - 0.5f));
        csmProjs[ci] = pr;
        csmMaxHalf[ci] = mh;
        csmValid[ci] = (mh < 0.480f) && (pr.z > 0.001f) && (pr.z < 0.999f);
    }
    int sel = -1;
    [unroll]
    for (int k = 0; k < 4; ++k)
    {
        if (sel < 0 && csmValid[k])
        {
            sel = k;
        }
    }
    if (sel < 0)
    {
        return 1.0f;
    }
    float vis = firedodoSampleShadowCascadePcf(
        csmProjs[sel],
        sel,
        effNdotL,
        extraReceiverBias + cascadeExtraBiases[sel],
        shadowDim,
        (sel == 3),
        screenPosXy);
    if (sel < 3 && csmMaxHalf[sel] > 0.432f)
    {
        int nextIdx = sel + 1;
        if (csmMaxHalf[nextIdx] < 0.495f && csmProjs[nextIdx].z > 0.001f && csmProjs[nextIdx].z < 0.999f)
        {
            float visNext = firedodoSampleShadowCascadePcf(
                csmProjs[nextIdx],
                nextIdx,
                effNdotL,
                extraReceiverBias + cascadeExtraBiases[nextIdx],
                shadowDim,
                (nextIdx == 3),
                screenPosXy);
            float blendT = smoothstep(0.432f, 0.480f, csmMaxHalf[sel]);
            vis = lerp(vis, visNext, blendT);
        }
    }
    float farFade = smoothstep(maxShadowDist, maxShadowDist * 0.92f, camDist);
    return lerp(1.0f, vis, farFade);
}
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
    inout float3 iblRadiance,
    inout float3 irradiance)
{
    const uint mpCount = min(uPunctualAndWaveBCounts.z, 16u);
    if (mpCount == 0u)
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
        const FiredodoGpuLocalProbeMeta pm = probeMetaBuf[pi];
        const float3 pCenter = pm.posAndRadius.xyz;
        const float pRadius = pm.posAndRadius.w;
        if (pRadius <= 0.05f || !isfinite(pRadius))
        {
            continue;
        }
        const float3 pExt = max(pm.extentsAndAmbiance.xyz, float3(0.15f, 0.15f, 0.15f));
        const bool isBox = (pm.extentsAndAmbiance.w >= 50.0f);
        const float4 pInvQuat = pm.invQuat;
        const float3 relPos = worldCamRel - pCenter;
        float normDist = 2.0f;
        if (isBox)
        {
            const float3 lRel = firedodoQuatRotate(pInvQuat, relPos);
            float3 q = abs(lRel) / pExt;
            normDist = max(q.x, max(q.y, q.z));
        }
        else
        {
            normDist = length(relPos) / pRadius;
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
        if (mipFlags.z > 0.5f && dot(R_ibl, R_ibl) > 1e-8f)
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
            accumIrr += targetIrr * w;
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
    return saturate(accumRadW);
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
    const float edgeFade = smoothstep(0.002f, 0.045f, edgeDist);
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

float3 firedodoEvaluateBindlessPunctualLights(
    float3 posCamRel,
    float3 N,
    float3 V,
    float3 linearAlbedo,
    float3 linearSpecTint,
    float roughness,
    float metallic,
    bool useGltfPbrBrdf,
    bool isTwoSidedCard,
    bool sssAllowSkin = false,
    bool sssAllowFoliage = false,
    bool sssAndBackfaceOnly = false)
{
    const uint lightCount = min(uPunctualAndWaveBCounts.x, 128u);
    if (lightCount == 0u)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const bool sssPunctualActive =
        ((uPunctualAndWaveBCounts.w & 2097152u) != 0u) && (sssAllowSkin || sssAllowFoliage);
    StructuredBuffer<FiredodoGpuPunctualLight> gPunctualLights = ResourceDescriptorHeap[uSrvHeapFrameBase + 8212u];
    SamplerState sClampUnbiased = SamplerDescriptorHeap[firedodoSamplerBankBase() + 8u];

    const bool isPlanarMirrorPass = ((uPassModeAndFlags & 262144u) != 0u);
    bool useClusteredLoop =
        ((uPunctualAndWaveBCounts.w & 131072u) != 0u) &&
        !isPlanarMirrorPass;
    uint clusterOffset = 0u;
    uint iterCount = isPlanarMirrorPass ? min(lightCount, 12u) : lightCount;
    if (useClusteredLoop)
    {
        const float4 cClip = mul(uMainViewProj, float4(posCamRel, 1.0f));
        if (cClip.w > 1e-4f)
        {
            const float2 cNdc = cClip.xy / cClip.w;
            const float2 cUv = float2(0.5f + 0.5f * cNdc.x, 0.5f - 0.5f * cNdc.y);
            if (cUv.x >= -0.02f && cUv.x <= 1.02f && cUv.y >= -0.02f && cUv.y <= 1.02f)
            {
                const uint tx = min(uint(max(floor(saturate(cUv.x) * 16.0f), 0.0f)), 15u);
                const uint ty = min(uint(max(floor(saturate(cUv.y) * 9.0f), 0.0f)), 8u);
                const float cNear = max(uClusteredAndSpecularAaParams.x, 0.01f);
                const float cFar = max(uClusteredAndSpecularAaParams.y, cNear + 1.0f);
                const float logZ = log2(max(cClip.w, cNear) / cNear) / max(log2(cFar / cNear), 1e-4f);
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
        else
        {
            useClusteredLoop = false;
        }
    }

    const float3 dc = linearAlbedo * 0.96f * (1.0f - metallic);
    const float3 sc = lerp(float3(0.04f, 0.04f, 0.04f), linearAlbedo, metallic);
    const float bpGloss = saturate(1.0f - roughness);
    const float bpSpecPow = exp2(7.5f * bpGloss + 1.0f);
    float3 totalLit = float3(0.0f, 0.0f, 0.0f);

    [loop]
    for (uint idx = 0u; idx < iterCount; ++idx)
    {
        uint li = idx;
        if (useClusteredLoop)
        {
            StructuredBuffer<uint> gClusterLightIndex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8234u];
            li = gClusterLightIndex[clusterOffset + idx];
        }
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
        const float normDistSq = saturate(distSq * rcp(max(radiusSq, 1e-8f)));
        const float edgeWin = 1.0f - normDistSq;
        const float falloffExp = clamp(colorFalloff.w, 0.0f, 4.0f);
        const float distAtten = (edgeWin * edgeWin) * rcp(1.0f + falloffExp * normDistSq * 2.75f);
        if (distAtten <= 1e-5f)
        {
            continue;
        }

        const float invDist = rsqrt(max(distSq, 1e-6f));
        const float dist = distSq * invDist;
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

        const float3 baseRad = max(colorFalloff.xyz, 0.0f) * (distAtten * coneAtten) * cookieRgb;
        if (dot(baseRad, float3(1.0f, 1.0f, 1.0f)) <= 1e-6f)
        {
            continue;
        }

        const float rawNdotL = unnormNdotL * invDist;
        const bool skipDirectForRestir = sssAndBackfaceOnly && !(isTwoSidedCard && rawNdotL <= 0.0f);
        const float effNdotL = isTwoSidedCard ? lerp(0.30f, 1.0f, abs(rawNdotL)) : saturate(rawNdotL);
        if (!skipDirectForRestir)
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
                    totalLit += clamp((isTwoSidedCard ? effNdotL : nlP) * (diffP + specP), 0.0f, 12.0f) * baseRad * 3.0f;
                }
                if (!sssAndBackfaceOnly && projAmbiance > 1e-4f)
                {
                    totalLit += dc * baseRad * (projAmbiance * 0.55f);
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
                        const float3 H_p = normalize(L_p + V);
                        const float NdotH_p = saturate(dot(evalN, H_p));
                        if (NdotH_p > 1e-4f)
                        {
                            specTerm = linearSpecTint * ((bpSpecPow + 2.0f) * 0.028f * bpGloss) * pow(NdotH_p, bpSpecPow) * effNdotL;
                        }
                    }
                    totalLit += (diffTerm + specTerm) * baseRad;
                }
                if (!sssAndBackfaceOnly && projAmbiance > 1e-4f)
                {
                    totalLit += linearAlbedo * baseRad * (projAmbiance * 0.55f);
                }
            }
        }
        // R81 (B12): Evaluate dermal & foliage SSS for local point/spot lights (essential in dark clubs/interiors).
        if (sssPunctualActive)
        {
            totalLit += firedodoEvalSubsurfaceScattering(
                linearAlbedo, N, V, L_p, baseRad * 0.70f, 1.0f,
                metallic, roughness, sssAllowFoliage, sssAllowSkin);
        }
    }
    return totalLit;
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
    const float sigma2 = clamp(uClusteredAndSpecularAaParams.z, 0.01f, 1.0f);
    const float kappa = clamp(uClusteredAndSpecularAaParams.w, 0.01f, 0.5f);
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
    bool isGltfPbr = ((matFlags & 32u) != 0u);
    const bool isTerrainMat = ((matFlags & 2048u) != 0u);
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

    // kMatFlagUnlitFullbright (1u << 20 = 0x00100000u) or kMatFlagImpostorSolidJellyDoll (1u << 21 = 0x00200000u):
    // Zero dependence on input.normalWS, NdotL, specular, env reflection, or CSM shadow map.
    // Paket 3: Allow legacy Fullbright+Shiny (uMaterialParams.y > 0) through the legacy path so applyLegacyEnv still runs.
    if ((matFlags & 0x00200000u) != 0u || ((matFlags & 0x00100000u) != 0u && (isGltfPbr || uMaterialParams.y <= 1e-4f)))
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
        outHdrGlowMask = saturate(fbHdrGlowMask);
        const float fbOutHdrAlpha = writeHdrGlowToAlpha ? outHdrGlowMask : outAlpha;
        if (useLinearMeshAlbedo)
        {
            return float4(firedodoSanitizeHdrRgb(lit), fbOutHdrAlpha);
        }
        return float4(firedodoSrgbToLinearRgb(saturate(lit)), fbOutHdrAlpha);
#elif defined(FIREDODO_PBR_SDR_COLOR) && defined(FIREDODO_SDR_WORLD_RTV)
        float3 mapped = saturate(lit);
        if (!isGltfPbr) mapped = firedodoSdrDecodeRgb(mapped);
        return float4(mapped, outAlpha);
#else
        float3 mapped = isGltfPbr ? firedodoLinearToSrgbRgb(lit) : saturate(lit);
        return float4(mapped, outAlpha);
#endif
    }
)") + std::string(R"(
    const float resolvedAlphaCutoff = uTexCoordScaleBias.z;
    // Only alpha-blend / 2-pass hair / hashed-alpha rigged cards use two-sided card lighting & CSM fallback;
    // solid BoM alpha-masked rigged bodies match opaque addons identically (DXR shadows, GTAO, SSS, NdotL).
    const bool isRiggedTwoSidedCard = ((matFlags & 128u) != 0u) &&
        ((matFlags & (16u | 256u | 512u | 16384u)) != 0u);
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
#ifdef FIREDODO_SM66_BINDLESS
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
    float roughness = isGltfPbr ? saturate(uMaterialParams.x) : clamp(uMaterialParams.x, 0.04f, 1.0f);
    float metallic = saturate(uMaterialParams.y);
    float emissiveBoost = max(uMaterialParams.z, 0.0f);
    float aoFactor = 1.0f;
    float3 specTint = uBaseColorFactor.rgb;
    float legacyGloss = saturate(1.0f - roughness);
    float legacyEnvIntensity = metallic;
    float2 detailUv = baseUv;
    float2 normUv = isTerrainMat ? baseUv : (baseUv * uTexCoordScaleBias.xy);
#if defined(FIREDODO_PBR_ROLE_UV) || defined(FIREDODO_SM66_BINDLESS)
    const float2 ormUv = ((matFlags & 262144u) != 0u) ? input.ormUv : detailUv;
    const float2 emissiveUv = ((matFlags & 262144u) != 0u) ? input.emissiveUv : detailUv;
#else
    const float2 ormUv = detailUv;
    const float2 emissiveUv = detailUv;
#endif
    const float2 dDetailUvDx = ddx(detailUv);
    const float2 dDetailUvDy = ddy(detailUv);
    const float2 dNormUvDx = ddx(normUv);
    const float2 dNormUvDy = ddy(normUv);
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
#ifdef FIREDODO_SM66_BINDLESS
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
            float4 specSample = firedodoSampleOrmWrap(detailUv, dDetailUvDx, dDetailUvDy);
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
    const float coplanarOpaqueW = firedodoComputeCoplanarOpaqueOverlayWeight(input.positionCS.xy, input.worldCamRel, shadowOverlayW);
    const bool isNonRiggedWorldOverlayAo = ((matFlags & 128u) == 0u) && !isRiggedTwoSidedCard && !isParticle;
    const float effGtaoOverlayW = isNonRiggedWorldOverlayAo ? max(coplanarOpaqueW, shadowOverlayW) : coplanarOpaqueW;
    const float gtaoAo = (effGtaoOverlayW > 1e-4f)
        ? firedodoSampleScreenGtao(input.positionCS.xy, effGtaoOverlayW)
        : (isRiggedTwoSidedCard ? 1.0f : firedodoSampleScreenGtao(input.positionCS.xy));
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
            roughness = clamp(1.0f - legacyGloss, 0.04f, 1.0f);
            smoothness = saturate(1.0f - roughness);
        }
        if ((uPunctualAndWaveBCounts.w & 262144u) != 0u &&
#ifdef FIREDODO_SM66_BINDLESS
            (uPassModeAndFlags & 262144u) == 0u &&
#endif
            roughness < 0.72f &&
            camDist <= 20.0f &&
            firedodoHasNonDefaultNormalMap())
        {
            float2 normDim = firedodoGetNormalDimensions();
            float fpTex = max(length(dNormUvDx * normDim), length(dNormUvDy * normDim));
            if (fpTex > 0.5f && (normDim.x > 32.0f || normDim.y > 32.0f))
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
                float fpWeight = clamp((fpTex - 0.5f) * 1.5f, 0.0f, 4.0f);
                specAaNormalMapVar = tapVar * fpWeight * 3.0f;
            }
        }
        float normZ = sqrt(saturate(1.0f - dot(normSampleXY, normSampleXY)));
        float3 nSample = float3(normSampleXY, max(normZ, 0.2f));
        if (!isSmoothHorizontalPond)
        {
            float normFootprint = max(length(dNormUvDx), length(dNormUvDy));
            float normDistFade = (1.0f - saturate((camDist - 12.0f) * 0.028f) * 0.68f)
                               * (1.0f - saturate((normFootprint - 0.010f) * 26.0f) * 0.65f);
            if (!isPbrMat)
            {
                normDistFade *= 0.85f;
            }
            nSample.xy *= normDistFade;
            nSample = normalize(float3(nSample.xy, max(nSample.z, 0.25f)));
            if (!isGltfPbr)
            {
                roughness = clamp(roughness + (1.0f - normDistFade) * 0.10f, 0.04f, 1.0f);
            }
        }
)") + std::string(R"(
        if (dot(nSample.xy, nSample.xy) > 1e-5f)
        {
            float3 dPosDx = dWorldPosDx;
            float3 dPosDy = dWorldPosDy;
            float2 dUvDx = dNormUvDx;
            float2 dUvDy = dNormUvDy;
            float3 dp2perp = cross(dPosDy, N);
            float3 dp1perp = cross(N, dPosDx);
            float3 T = dp2perp * dUvDx.x + dp1perp * dUvDy.x;
            float3 B = dp2perp * dUvDx.y + dp1perp * dUvDy.y;
            float maxTB = max(dot(T, T), dot(B, B));
            const bool isGltfMesh = isGltfPbr && !isTerrainMat;
            // A small atlas cell or a close camera can give a valid frame with very small screen-space derivatives;
            // guard subnormal underflow so rsqrt(maxTB) never overflows to INF/NaN on grazing PBR alpha decals.
            const bool hasUsableFrame = (hasAuthoredTextureAnimation || isGltfMesh || isRiggedTwoSidedCard)
                ? (maxTB > 1e-34f && isfinite(maxTB))
                : (maxTB > 1e-10f);
            if (hasUsableFrame)
            {
                float invMax = rsqrt(maxTB);
                // Remove the raster chart orientation for PBR and two-sided rigged cards, using the mesh normal
                // before it was turned toward the camera to preserve backface parity.
                const float chartOrientation = ((isGltfMesh || isRiggedTwoSidedCard) &&
                    dot(input.normalWS, cross(dPosDx, dPosDy)) < 0.0f) ? -1.0f : 1.0f;
                float3 perturbedN = N * nSample.z + (T * nSample.x + B * nSample.y) * (invMax * chartOrientation);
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

    if ((uPunctualAndWaveBCounts.w & 67108864u) != 0u)
    {
#ifdef FIREDODO_SM66_BINDLESS
        const bool weatherIsRiggedAvatar =
            ((gDrawPackets[gFiredodoActiveDrawPacketIndex].metaPacked.z >> 30u) == 2u) ||
            ((matFlags & 128u) != 0u);
#else
        const bool weatherIsRiggedAvatar = ((matFlags & 128u) != 0u);
#endif
        float weatherWetAmt = 0.0f;
        firedodoApplyWeatherSurfacePbr(
            input.worldCamRel + uCameraOriginAndTime.xyz,
            camDistSq * invCamDist,
            weatherIsRiggedAvatar,
            isExplicitMirrorFrag,
            useLinearMeshAlbedo,
            metallic,
            albedo,
            roughness,
            N,
            weatherWetAmt);
        if (weatherWetAmt > 0.01f)
        {
            smoothness = saturate(1.0f - roughness);
            legacyGloss = max(legacyGloss, smoothness * weatherWetAmt);
            legacyEnvIntensity = max(legacyEnvIntensity, weatherWetAmt * 0.45f);
        }
    }

    const float3 specAaDndu = ddx(N);
    const float3 specAaDndv = ddy(N);
    const float preSpecAaRoughness = roughness;
    roughness = firedodoApplySpecularAA(roughness, specAaDndu, specAaDndv, specAaNormalMapVar);
    float specAaEnvFilter = 0.0f;
    float3 specAaFilteredN = N;
    if ((uPunctualAndWaveBCounts.w & 262144u) != 0u)
    {
        smoothness = saturate(1.0f - roughness);
        legacyGloss = min(legacyGloss, smoothness);
        specAaEnvFilter = saturate((roughness - preSpecAaRoughness) * 2.8f);
        if (specAaEnvFilter > 0.0f)
        {
            specAaFilteredN = normalize(lerp(N, geomN, specAaEnvFilter * 0.90f));
        }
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
)") + std::string(R"(
    // Match Stock SL alphaF.glsl & pbralphaF.glsl: firedodoOrientLitNormal already flips back-facing
    // triangle normals toward the camera (gl_FrontFacing ? 1 : -1), so rigged alpha-blend clothing,
    // makeup, and hair use true camera-oriented frontLitNdotL & N (no fake backlit absNdotL rim wrap).
    float absNdotL = abs(dot(N, L));
    float absGeomNdotL = abs(dot(geomN, L));
    float frontLitNdotL = saturate(dot(N, L));
    float3 sunN = (dot(N, L) >= 0.0f) ? N : -N;
    float NdotL = isTwoSidedBlinnFoliage
        ? (((matFlags & 1u) != 0u)
            ? max(absNdotL * 0.85f, absGeomNdotL * 0.65f)
            : (lerp(0.55f, 1.0f, absGeomNdotL) * max(absGeomNdotL, 0.35f)))
        : frontLitNdotL;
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
    const bool allowScreenShadow = !isRiggedTwoSidedCard && !litParticleActive;
    float shadowVis = 1.0f;
#ifdef FIREDODO_SM66_BINDLESS
    const bool isNonRiggedWorldOverlay = ((matFlags & 128u) == 0u) && !isRiggedTwoSidedCard;
    const float effSsShadowW = isNonRiggedWorldOverlay ? max(coplanarOpaqueW, shadowOverlayW) : coplanarOpaqueW;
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
    shadowVis *= firedodoEvalCloudShadowFactor(input.worldCamRel, L);

    float3 sssSunLin = float3(0.0f, 0.0f, 0.0f);
    float3 sssAmbLin = float3(0.0f, 0.0f, 0.0f);
    float3 lit = float3(0.0f, 0.0f, 0.0f);
    float3 a4LinearHorizonFog = float3(0.0f, 0.0f, 0.0f);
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
            ? (firedodoSrgbToLinearRgb(max(a4Sunlight * exp(-lightAtten * aboveHorizonFactor), 0.0f)) * a4SunScale)
            : sunlit;
        a4LinearHorizonFog = linAmbSky * 0.95f + linSunSky * 0.08f;
        float3 R_ibl = reflect(-V, specAaFilteredN);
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
        const float roughIblPrefilter = max(
            smoothstep(0.28f, 0.72f, roughness) * 0.85f,
            (isTwoSidedBlinnFoliage || isPbrCutoutFoliage) ? 0.80f : 0.0f);
        iblRadiance = lerp(iblRadiance, linAmbSky * 0.65f, roughIblPrefilter);
        float rDotSun = saturate(dot(R_ibl, L));
        if (rDotSun > 0.0f && shadowVis > 1e-4f)
        {
            float sunGloss = saturate(1.0f - roughness);
            float sunPow = lerp(4.0f, 128.0f, sunGloss);
            float preSunPow = lerp(4.0f, 128.0f, saturate(1.0f - preSpecAaRoughness));
            float sunNorm = (specAaEnvFilter > 0.0f) ? ((sunPow + 2.0f) / max(preSunPow + 2.0f, 6.0f)) : 1.0f;
            const float foliageSheenAtten = (isTwoSidedBlinnFoliage || isPbrCutoutFoliage) ? (1.0f - 0.65f * specAaEnvFilter) : 1.0f;
            iblRadiance += linSunSky * pow(rDotSun, sunPow) * sunNorm * (0.15f + 0.85f * sunGloss * sunGloss) * shadowVis * foliageSheenAtten;
            legacyEnvRad += linSunSky * pow(rDotSun, 96.0f) * shadowVis * foliageSheenAtten;
        }

        float probeAmbScale = max(0.0f, uReflectionProbeParams.w);
        float skyHdrScale = max(abs(uEepSunColorAndIntensity.w), 0.05f);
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
                : saturate(N.z * 0.5f + 0.5f);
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
                smoothstep(0.28f, 0.72f, roughness) * 0.90f,
                (isTwoSidedBlinnFoliage || isPbrCutoutFoliage) ? 0.84f : 0.0f);
            skyRefl = lerp(skyRefl, probe0Irr, roughSkyPrefilter);
            if (rDotSun > 0.0f && shadowVis > 1e-4f)
            {
                float sunGloss = saturate(1.0f - roughness);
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

        const bool skipGtaoBentNormal = isRiggedTwoSidedCard || (!isGltfPbr && !isTerrainMat) || ((matFlags & 128u) != 0u);
        const float probeRadRoughness = (!isGltfPbr && legacyGloss <= 1e-4f && legacyEnvIntensity > 1e-4f) ? 0.0f : roughness;
        float capturedRadWeight = 0.0f;
#if defined(FIREDODO_PBR_CAPTURED_IBL) || defined(FIREDODO_SM66_BINDLESS)
#ifdef FIREDODO_SM66_BINDLESS
        const bool capturedIblActive = isBindlessCapturedIblActive();
#else
        const bool capturedIblActive = true;
#endif
        {
            const float capturedProbeRadius = uReflectionProbePosRadius.w;
            if (capturedIblActive && capturedProbeRadius > 0.0f && isfinite(capturedProbeRadius) &&
                (uReflectionProbeParams.z > 0.5f || (!a4ClassicMode && uReflectionProbeParams.y > 0.5f)))
            {
                float3 probeOffset = (input.worldCamRel - uReflectionProbePosRadius.xyz) / capturedProbeRadius;
                float probeOffsetSq = dot(probeOffset, probeOffset);
                if (probeOffsetSq < 1.0f)
                {
                    float probeWeight = 1.0f - smoothstep(0.64f, 1.0f, probeOffsetSq);
                    float reflLenSq = dot(R_ibl, R_ibl);
                    if (uReflectionProbeParams.z > 0.5f && reflLenSq > 1e-8f && isfinite(reflLenSq))
                    {
                        float3 ray = R_ibl * rsqrt(reflLenSq);
                        float projected = dot(probeOffset, ray);
                        float sphereExit = sqrt(max(0.0f, projected * projected + 1.0f - probeOffsetSq)) - projected;
                        float3 probeDir = probeOffset + sphereExit * ray;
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
                            ? N
                            : firedodoSampleScreenGtaoBentNormal(input.positionCS.xy, N, gtaoBentConfProbe);
                        float projN = dot(probeOffset, irrN);
                        float exitN = sqrt(max(0.0f, projN * projN + 1.0f - probeOffsetSq)) - projN;
                        float3 probeNormDir = probeOffset + exitN * irrN;
                        float3 capturedIrr = max(0.0f, firedodoSampleIrrProbeCubeLevel(probeNormDir, 0.0f).rgb) * probeAmbScale;
                        float3 targetIrr = lerp(amblit, capturedIrr, min(probeAmbScale, 1.0f));
                        irradiance = lerp(irradiance, targetIrr, probeWeight);
                    }
                }
            }
        }
#ifdef FIREDODO_SM66_BINDLESS
        const uint activeMultiProbeCount = min(uPunctualAndWaveBCounts.z, 16u);
        if (activeMultiProbeCount > 0u && (uPassModeAndFlags & 262144u) == 0u)
        {
            float gtaoBentConfMp = 0.0f;
            float3 irrDirN = skipGtaoBentNormal
                ? N
                : firedodoSampleScreenGtaoBentNormal(input.positionCS.xy, N, gtaoBentConfMp);
            const float mpRadW = firedodoEvaluateBindlessMultiProbes(
                input.worldCamRel,
                R_ibl,
                irrDirN,
                probeRadRoughness,
                probeAmbScale,
                !a4ClassicMode,
                amblit,
                iblRadiance,
                irradiance);
            capturedRadWeight = max(capturedRadWeight, mpRadW);
            if (!isGltfPbr && mpRadW > 1e-4f)
            {
                legacyEnvRad = lerp(legacyEnvRad, iblRadiance, mpRadW);
            }
        }
#endif
        float mirrorBlend = 0.0f;
#ifdef FIREDODO_SM66_BINDLESS
        float3 mirrorLinRgb = float3(0.0f, 0.0f, 0.0f);
        if (firedodoSamplePlanarHeroMirror(input.worldCamRel, geomN, N, planarSampleRoughness, matFlags, isTerrainMat, mirrorLinRgb, mirrorBlend))
        {
            const float radianceWeight = legacyPlanarEnvWeight > 0.0f ? mirrorBlend * legacyPlanarEnvWeight : mirrorBlend;
            iblRadiance = lerp(iblRadiance, mirrorLinRgb, radianceWeight);
            legacyEnvRad = lerp(legacyEnvRad, mirrorLinRgb, radianceWeight);
        }
#endif
#endif
        sssSunLin = a4ClassicMode ? (linSunSky * 1.35f) : max(sunlit, 0.0f);
        sssAmbLin = a4ClassicMode ? (firedodoSrgbToLinearRgb(max(irradiance * 0.9f, 0.0f)) * aoFactor) : max(irradiance * aoFactor, 0.0f);
)") + std::string(R"(
        if (isGltfPbr)
        {
            float nv = clamp(abs(dot(N, V)), 0.001f, 1.0f);
            float so = saturate(pow(nv + matAoFactor, 2.0f) - 1.0f + matAoFactor);
            iblRadiance *= lerp(so, 1.0f, clamp((1.0f - roughness) * 0.75f, 0.0f, 0.85f));
            float gtaoSpecOcc = computeSpecularAO(nv, gtaoAo, roughness, uPunctualAndWaveBCounts.w);
            if (!isRiggedTwoSidedCard)
            {
                float gtaoBentConfSpec = 0.0f;
                const float3 gtaoBentSpecN = firedodoSampleScreenGtaoBentNormal(input.positionCS.xy, N, gtaoBentConfSpec);
                if (gtaoBentConfSpec > 0.01f)
                {
                    const float bentSpecVis = smoothstep(-0.18f, 0.32f, dot(R_ibl, gtaoBentSpecN));
                    gtaoSpecOcc *= lerp(1.0f, bentSpecVis, gtaoBentConfSpec * (1.0f - roughness * 0.55f));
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
            if (isPbrFoliageCard && dot(N, L) <= 0.0f)
            {
                nlPunctual = lerp(0.22f, 0.55f, absNdotL);
                specPunctual *= 0.10f;
            }

            float overlayIndirectOcc = 1.0f;
#ifdef FIREDODO_SM66_BINDLESS
            if (((uPassModeAndFlags & 0xFFu) >= 4u) &&
                (uDxrPhase2Params.x > 1.5f))
            {
                const float sunPresence = smoothstep(0.05f, 0.25f, max(sunlit.r, max(sunlit.g, sunlit.b)));
                const float targetOverlayMin = lerp(0.20f, 0.52f, sunPresence);
                if (isRiggedTwoSidedCard && !isParticle)
                {
                    // Align shadowed rigged alpha-blend / 2-pass hair fringe with PSDxrHdrComposite's
                    // daylight-aware indirect floor on opaque avatar bodies.
                    overlayIndirectOcc = lerp(1.0f, targetOverlayMin, sunPresence * (1.0f - shadowVis));
                }
                else if (((matFlags & 16u) != 0u) &&
                         isNonRiggedWorldOverlay &&
                         !isParticle)
                {
                    // Align shadowed matte PBR alpha-blend overlays (e.g. beach sand/grass skirts even >14 cm
                    // above underlying rock/sand) with PSDxrHdrComposite's indirect floor while sparing glass/glows.
                    const bool isMatteWorldOverlay =
                        (outAlpha > 0.05f) && (roughness >= 0.25f) && (metallic < 0.5f) && (hdrGlowMask < 0.05f);
                    const float overlayOccW = max(
                        effSsShadowW,
                        isMatteWorldOverlay ? (smoothstep(0.05f, 0.25f, outAlpha) * sunPresence) : 0.0f);
                    if (overlayOccW > 1e-4f)
                    {
                        overlayIndirectOcc = lerp(1.0f, targetOverlayMin, overlayOccW * (1.0f - shadowVis));
                    }
                }
            }
#endif
            float3 pbrColor = irradiance * dc * aoFactor * overlayIndirectOcc;
            iblSpec *= overlayIndirectOcc;
            if (a4ClassicMode)
            {
                // deferredUtil.glsl:608-615 classic_mode > 0
                float3 finalAmbient = firedodoSrgbToLinearRgb(irradiance * 0.9f) * dc * aoFactor;
                float3 sunTerm = firedodoSrgbToLinearRgb(
                    firedodoLinearToSrgbRgb(min(pow(nlPunctual, 1.2f), shadowVis).xxx) * sunlit * 0.7f) * 3.141592653589793f;
                float3 finalSun = clamp(sunTerm * ((diffPunctual + specPunctual) * shadowVis), 0.0f, 10.0f);
                const float3 finalSunSrgb = firedodoLinearToSrgbRgb(finalSun) * 1.1f;
                pbrColor = firedodoSrgbToLinearRgb(
                    firedodoLinearToSrgbRgb(finalAmbient) + finalSunSrgb);
                splitDiffAmb = max(pbrColor - firedodoSrgbToLinearRgb(finalSunSrgb), 0.0f);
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
            float overlayIndirectOccBp = 1.0f;
#ifdef FIREDODO_SM66_BINDLESS
            if (((uPassModeAndFlags & 0xFFu) >= 4u) &&
                (uDxrPhase2Params.x > 1.5f))
            {
                const float sunPresenceBp = smoothstep(0.05f, 0.25f, max(sunlit.r, max(sunlit.g, sunlit.b)));
                const float targetOverlayMinBp = lerp(0.20f, 0.52f, sunPresenceBp);
                if (isRiggedTwoSidedCard && !isParticle)
                {
                    overlayIndirectOccBp = lerp(1.0f, targetOverlayMinBp, sunPresenceBp * (1.0f - shadowVis));
                }
                else if (((matFlags & 16u) != 0u) &&
                         isNonRiggedWorldOverlay &&
                         !isParticle)
                {
                    const bool isMatteWorldOverlayBp =
                        (outAlpha > 0.05f) && (legacyEnvIntensity < 0.35f) && (hdrGlowMask < 0.05f);
                    const float overlayOccWBp = max(
                        effSsShadowW,
                        isMatteWorldOverlayBp ? (smoothstep(0.05f, 0.25f, outAlpha) * sunPresenceBp) : 0.0f);
                    if (overlayOccWBp > 1e-4f)
                    {
                        overlayIndirectOccBp = lerp(1.0f, targetOverlayMinBp, overlayOccWBp * (1.0f - shadowVis));
                    }
                }
            }
#endif
            float3 bpDiffuse;
            if (a4ClassicMode)
            {
                // I8: Keep original sRGB-domain ambient+sun sum (matching softenLightF.glsl & PBR classic mode)
                // and derive splitDiffAmb by subtracting sun-only linear contribution.
                float daCls = pow(NdotL, 1.2f);
                float3 sunContribCls = min(daCls, shadowVis).xxx;
                const float3 bpSunTerm = firedodoLinearToSrgbRgb(sunContribCls) * sunlit * 0.7f;
                const float3 bpScale = albedo * kD_bp * matAoFactor;
                bpDiffuse = firedodoSrgbToLinearRgb(
                    irradiance * (0.9f * bpEffGtao * overlayIndirectOccBp) + bpSunTerm) * bpScale;
                const float3 bpSunOnlyLin = firedodoSrgbToLinearRgb(bpSunTerm) * bpScale;
                splitDiffAmb = max(bpDiffuse - bpSunOnlyLin, 0.0f);
            }
            else
            {
                splitDiffAmb = max(albedo * kD_bp * irradiance * bpEffAoFactor * overlayIndirectOccBp, 0.0f);
                bpDiffuse = albedo * kD_bp * (irradiance * bpEffAoFactor * overlayIndirectOccBp + sunlit * (NdotL * shadowVis));
            }
            float3 sunSpecCol = a4ClassicMode ? firedodoSrgbToLinearRgb(max(sunlit, 0.0f)) : sunlit;
            float3 bpSpecN = specAaFilteredN;
            float3 bpSpec = firedodoEvalLegacyBlinnSpec(bpSpecN, V, L, legacyGloss, shadowVis, sunSpecCol, bpSpecTint);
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
                float envShadowAtten = lerp(lerp(0.35f, 1.0f, shadowVis), 1.0f, max(bpMirrorBoost, capturedRadWeight * shinyMirrorHint));
                const float bpSpecAo = matAoFactor * computeSpecularAO(NdotV, bpEffGtao, roughness, uPunctualAndWaveBCounts.w);
                lit = bpDiffuse;
                const bool allowBpGlare = ((matFlags & 16u) != 0u) && (((matFlags & 256u) == 0u) || ((matFlags & 512u) != 0u));
                firedodoApplyLegacyGlossAndEnv(
                    lit, albedo, bpSpec, iblRadiance * overlayIndirectOccBp, legacyEnvRad * overlayIndirectOccBp, bpSpecTint, legacyGloss, envMask,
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
            N,
            V,
            L,
            sssSunLin,
            shadowVis,
            isGltfPbr ? metallic : 0.0f,
            isGltfPbr ? roughness : 0.5f,
            isTwoSidedBlinnFoliage || isPbrCutoutFoliage,
            (matFlags & 128u) != 0u);
        if (useLinearMeshAlbedo)
        {
            lit += sssAdd;
        }
        else if (dot(sssAdd, float3(1.0f, 1.0f, 1.0f)) > 1e-6f)
        {
            lit = firedodoLinearToSrgbRgb(firedodoSrgbToLinearRgb(max(lit, 0.0f)) + sssAdd);
        }
    }

#ifdef FIREDODO_SM66_BINDLESS
    // Wildfire R154 + R159e + I5/I7: When ReSTIR DI handles opaque/masked local lights with hardware DXR shadows,
    // skip unshadowed raster direct punctual lights on dry opaque/masked surfaces while preserving:
    //  - skin SSS and two-sided foliage backface illumination (I5/F11), and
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
    const bool punctualAllowSkin = !isParticle && !isRiggedTwoSidedCard && ((matFlags & 128u) != 0u);
    const bool punctualAllowFoliage = !isParticle && (isTwoSidedBlinnFoliage || isPbrCutoutFoliage);
    const bool needRestirSssOrBackface =
        restirDiHandlesOpaquePunctual && (punctualAllowSkin || punctualAllowFoliage);
    const bool partialSubmergedDirect =
        restirDiHandlesOpaquePunctual && (puncSubmergedRasterW > 0.001f);
    if (hasPunctualLights && (!restirDiHandlesOpaquePunctual || needRestirSssOrBackface || partialSubmergedDirect))
    {
        const float3 linAlbForPunctual = useLinearMeshAlbedo ? albedo : firedodoSrgbToLinearRgb(max(albedo, 0.0f));
        const float3 linSpecTintForPunctual = !isGltfPbr
            ? firedodoSrgbToLinearRgb(max(specTint, 0.0f))
            : float3(1.0f, 1.0f, 1.0f);
        float3 punctualHdr = firedodoEvaluateBindlessPunctualLights(
            input.worldCamRel,
            N,
            V,
            linAlbForPunctual,
            linSpecTintForPunctual,
            roughness,
            isGltfPbr ? metallic : 0.0f,
            isGltfPbr,
            isTwoSidedBlinnFoliage || litParticleActive,
            punctualAllowSkin,
            punctualAllowFoliage,
            restirDiHandlesOpaquePunctual && !partialSubmergedDirect);
        if (partialSubmergedDirect)
        {
            punctualHdr *= needRestirSssOrBackface ? max(puncSubmergedRasterW, 0.5f) : puncSubmergedRasterW;
        }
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
        if ((uPunctualAndWaveBCounts.w & 32768u) != 0u)
        {
            const float3 uwCaustics = firedodoEvalWaterCausticsLinear(fragWorldPos, waterHeightZ, camUnderwater, shadowVis);
            litLin += uwCaustics * clamp(litLin * 1.35f + 0.08f, 0.08f, 1.35f);
        }
        litLin = firedodoApplyStockWaterFogStepLinear(litLin, waterPathLen, rayDirZ, uwFogLin, activeKd, uwKs, activeE0, useOpaquePow17);
        if (useLinearMeshAlbedo)
        {
            lit = litLin;
        }
        else
        {
#ifdef FIREDODO_HDR_WORLD_RTV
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
    }

#ifdef FIREDODO_HDR_WORLD_RTV
#ifdef FIREDODO_SM66_BINDLESS
    // I16: Never write main-view indirect split targets during planar mirror pass (bit 262144u).
    if (!emitDualSrcGlow && writeHdrGlowToAlpha && uDxrPhase2Params.x > 0.5f && useLinearMeshAlbedo && !applyUwHere &&
        ((uPassModeAndFlags & 262144u) == 0u))
    {
        RWTexture2D<float4> uSplitDiff = ResourceDescriptorHeap[uSrvHeapFrameBase + 8208u];
        RWTexture2D<float4> uSplitSpec = ResourceDescriptorHeap[uSrvHeapFrameBase + 8209u];
        const uint2 splitPx = uint2(input.positionCS.xy);
        uSplitDiff[splitPx] = float4(max(splitDiffAmb, 0.0f), 1.0f);
        uSplitSpec[splitPx] = float4(max(splitSpecIbl, 0.0f), 1.0f);
    }
#endif
    outHdrGlowMask = saturate(hdrGlowMask);
    const float finalHdrAlpha = writeHdrGlowToAlpha ? outHdrGlowMask : outAlpha;
    float3 finalHdrRgb = useLinearMeshAlbedo ? max(lit, 0.0f) : firedodoSrgbToLinearRgb(saturate(lit));
#ifdef FIREDODO_SM66_BINDLESS
    if (!writeHdrGlowToAlpha && !camUnderwater && ((matFlags & 16u) != 0u))
    {
        finalHdrRgb = firedodoApplyVolFogFroxel3dLinear(finalHdrRgb, input.positionCS.xy, camDistSq * invCamDist, 1.0f);
    }
#endif
    return float4(firedodoSanitizeHdrRgb(finalHdrRgb), finalHdrAlpha);
#elif defined(FIREDODO_PBR_SDR_COLOR) && defined(FIREDODO_SDR_WORLD_RTV)
    float3 mapped = saturate(lit);
    if (!isGltfPbr) mapped = firedodoSdrDecodeRgb(mapped);
    return float4(mapped, outAlpha);
#else
    float3 mapped = isGltfPbr ? firedodoLinearToSrgbRgb(lit) : saturate(lit);
    return float4(mapped, outAlpha);
#endif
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
        firedodoApplyBayerDitherClip(input.positionCS.xy, pkt.metaPacked.y);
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
        firedodoApplyBayerDitherClip(input.positionCS.xy, pkt.metaPacked.y);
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
    float2 baseUv = ((matFlags & 2048u) != 0u) ? (input.uv * pkt.texCoordScaleBias.xy) : input.uv;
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
    float vertexAndFactorAlpha = input.color.a * uBaseColorFactor.a;
    const bool isPbrAlphaBlend = (matFlags & (32u | 16u)) == (32u | 16u);
    const bool isHashedAlpha = ((matFlags & 16384u) != 0u);
#if defined(FIREDODO_PBR_AUTHORED_MASK) || defined(FIREDODO_SM66_BINDLESS)
    const bool authoredPbrMask = usesAuthoredPbrMask(matFlags);
    const bool alphaMask = alphaCutoff > 0.0f || authoredPbrMask;
    float baseAlpha = (alphaMask || isHashedAlpha || ((matFlags & 16u) != 0u)) ? (texColor.a * vertexAndFactorAlpha) : vertexAndFactorAlpha;
    if (isHashedAlpha)
    {
        const float3 hashedWorldPos = input.worldCamRel + uCameraOriginAndTime.xyz;
        const float threshold = firedodoHashedAlphaThreshold(hashedWorldPos, (uint)uWaveDVisualParams.w);
        clip(baseAlpha - threshold);
    }
    else if (alphaMask)
#else
    float baseAlpha = ((alphaCutoff > 0.0f) || isHashedAlpha || ((matFlags & 16u) != 0u)) ? (texColor.a * vertexAndFactorAlpha) : vertexAndFactorAlpha;
    if (isHashedAlpha)
    {
        const float3 hashedWorldPos = input.worldCamRel + uCameraOriginAndTime.xyz;
        const float threshold = firedodoHashedAlphaThreshold(hashedWorldPos, (uint)uWaveDVisualParams.w);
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
    const bool isRiggedHairCorePass = ((matFlags & 256u) != 0u) && ((matFlags & 512u) == 0u);
    float outAlpha = 1.0f;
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
        clip(bodyDepthAlpha - 0.25f);
        return float4(0.0f, 0.0f, 0.0f, bodyDepthAlpha);
    }
#elif defined(FIREDODO_PRE_WATER_BODY_DEPTH)
    clip(outAlpha - 0.25f);
    return float4(0.0f, 0.0f, 0.0f, outAlpha);
#endif
    if (isRiggedHairCorePass)
    {
        outGlowMask = 0.0f;
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    }
#ifdef FIREDODO_SM66_BINDLESS
    const bool isParticleDraw = ((pkt.metaPacked.x & 2048u) != 0u);
    const bool writeGlowToHdrAlpha = ((uPassModeAndFlags & 0xFFu) < 4u);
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
float3 reconstructWaterScenePosCamRel(float2 uv, float rawDepth)
{
    const float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    const float4 h = mul(uMainInvViewProj, float4(ndc, rawDepth, 1.0f));
    const float invW = (abs(h.w) > 1e-7f) ? (1.0f / h.w) : 1e7f;
    return h.xyz * invW;
}
#endif

float firedodoAboveWaterReflectionWeight(float nDotV, float nativeWeight)
{
    const uint waterSchlickFresnelFlag = 8192u;
    const float eepFresnelScale = clamp(uEepWaterNormalAndFresnel.z, 0.0f, 1.0f);
    const float eepFresnelOffset = clamp(uEepWaterNormalAndFresnel.w, 0.0f, 1.0f);
    if ((uPunctualAndWaveBCounts.w & waterSchlickFresnelFlag) == 0u)
    {
        // R80 (A10): Honor EEP fresnelScale and fresnelOffset on the classic water Fresnel path.
        const float eepTerm = saturate(eepFresnelOffset + eepFresnelScale * pow(1.0f - saturate(nDotV), 3.6f));
        return lerp(nativeWeight, eepTerm, 0.75f);
    }
    // Blend physical IOR 1.333 Fresnel with authored EEP Fresnel (matching classic 0.75-0.80 presence)
    // so steep/overhead viewing angles retain realistic SL water surface reflection instead of looking
    // overly clear straight to the seabed.
    const float eepTerm = saturate(eepFresnelOffset + eepFresnelScale * pow(1.0f - saturate(nDotV), 3.6f));
    const float f0 = clamp(0.0203f + (eepFresnelOffset - 0.50f) * 0.04f, 0.01f, 0.08f);
    const float schlick = f0 + (1.0f - f0) * pow(1.0f - saturate(nDotV), 5.0f);
    const float physW = saturate(schlick * lerp(0.75f, 1.25f, eepFresnelScale));
    return lerp(physW, max(physW, eepTerm), 0.78f);
}
)"
R"(
// Section 9B/9C Step 1-2 & 9E: Single-source 256m-periodic 3-band 24-wave Trochoidal Gerstner ocean solver
// (omega = sqrt(g * |k|)) with spectral band weighting (long swell ~32-62m / mid ~12.5-23m / chop ~6-9.3m),
// EEP w2Dir cross-swell, C1 travelling wave-set envelope, and exact 2x2 Jacobian compression (lambdaMin),
// shared across VSWaterMain, PSWaterMain, and CPU evalRegionWaterWaveHeightCpu.
void firedodoEvalRegionWaterGerstner(
    float2 worldXY,
    float t,
    float2 w1Dir,
    float2 w2Dir,
    float2 windXY,
    float waveletScale,
    float waveStrength,
    float geoWaveScale,
    float dist,
    float4 spectralParams,
    float4 motionParams,
    out float3 outDispXYZ,
    out float2 outSlopeXY,
    out float outCrest01,
    out float outFold01)
{
    outDispXYZ = float3(0.0f, 0.0f, 0.0f);
    outSlopeXY = float2(0.0f, 0.0f);
    outCrest01 = 0.0f;
    outFold01 = 0.0f;
    if (waveStrength <= 1e-3f)
    {
        return;
    }
    const float distFade = 1.0f - smoothstep(140.0f, 420.0f, dist);
    if (distFade <= 1e-3f)
    {
        return;
    }

    const float longW = clamp(spectralParams.x, 0.0f, 2.0f);
    const float midW = clamp(spectralParams.y, 0.0f, 2.0f);
    const float chopW = clamp(spectralParams.z, 0.0f, 2.0f);
    const float steepMul = clamp(spectralParams.w, 0.10f, 1.40f);
    const float groupStr = saturate(motionParams.y);
    const float crossSwell = saturate(motionParams.z);
    const float spreadExp = clamp(motionParams.w, 2.0f, 14.0f);
    const float crossExp = max(spreadExp * 0.85f, 2.5f);

    const float2 primaryRaw = w1Dir + windXY * 0.45f;
    const float primaryLen = length(primaryRaw);
    const float primaryEnergy = clamp(primaryLen, 0.15f, 7.0f);
    const float2 domDir1 = (primaryLen > 1e-4f) ? (primaryRaw / primaryLen) : float2(0.85f, -0.52f);

    // Secondary cross-swell direction from EEP w2Dir (biases smoothly to ~52 deg if nearly parallel to primary).
    const float d2Len = length(w2Dir);
    float2 domDir2 = (d2Len > 1e-4f)
        ? (w2Dir / d2Len)
        : float2(domDir1.x * 0.5736f - domDir1.y * 0.8192f, domDir1.x * 0.8192f + domDir1.y * 0.5736f);
    const float d12Abs = abs(dot(domDir2, domDir1));
    if (d12Abs > 0.86f)
    {
        const float2 rotDir = float2(domDir1.x * 0.6157f - domDir1.y * 0.7880f, domDir1.x * 0.7880f + domDir1.y * 0.6157f);
        domDir2 = normalize(lerp(domDir2, rotDir, smoothstep(0.86f, 0.99f, d12Abs)));
    }

    const float scaleMod = clamp(2.0f / max(waveletScale, 0.25f), 0.72f, 1.35f);
    const float kBase = 6.28318530718f / 256.0f; // exact 256m region-periodic base wavenumber

    // C1-continuous 256m-periodic travelling wave-set envelope (deep-water group speed = 0.5 * c_p).
    float groupEnv = 1.0f;
    if (groupStr > 1e-3f)
    {
        const float kInvSqrt5 = 0.4472135955f;
        const float2 kG0 = float2(2.0f, 1.0f) * kBase;
        const float2 kG1 = float2(-1.0f, 2.0f) * kBase;
        const float kGMag = 2.2360679775f * kBase;
        const float omegaG = 0.5f * sqrt(9.81f * kGMag);
        const float align0 = dot(domDir1, float2(2.0f, 1.0f) * kInvSqrt5);
        const float align1 = dot(domDir1, float2(-1.0f, 2.0f) * kInvSqrt5);
        const float s0 = (align0 >= 0.0f) ? 1.0f : -1.0f;
        const float s1 = (align1 >= 0.0f) ? 1.0f : -1.0f;
        const float gBeat0 = sin(s0 * dot(kG0, worldXY) - omegaG * t + 0.37f);
        const float gBeat1 = sin(s1 * dot(kG1, worldXY) - omegaG * t + 1.91f);
        const float groupWave = (align0 * align0) * gBeat0 + (align1 * align1) * gBeat1;
        groupEnv = lerp(1.0f, clamp(0.55f + 0.65f * groupWave, 0.28f, 1.32f), groupStr);
    }

    // 3 fixed 256m-periodic bands (8 + 8 + 8 = 24 integer vectors) spanning all 360 deg.
    // Exact mirror of CPU evalRegionWaterWaveHeightCpu (zero sim-border seams, zero phase swimming!).
    static const float2 kIntVecs[24] = {
        // Band 0 (0..7): Long Swell (~32.8..62.1 m)
        float2(  4.0f,   1.0f), float2(  5.0f,   4.0f), float2(  1.0f,   5.0f), float2( -5.0f,   6.0f),
        float2( -6.0f,   1.0f), float2( -5.0f,  -3.0f), float2( -1.0f,  -7.0f), float2(  5.0f,  -6.0f),
        // Band 1 (8..15): Mid Wind-Waves (~12.5..23.3 m)
        float2( 11.0f,   0.0f), float2( 12.0f,  11.0f), float2(  2.0f,  13.0f), float2(-14.0f,  15.0f),
        float2(-13.0f,  -2.0f), float2(-11.0f, -13.0f), float2(  1.0f, -19.0f), float2( 10.0f, -10.0f),
        // Band 2 (16..23): Short Chop (~6.0..9.3 m, above 1m dense-grid Nyquist)
        float2( 27.0f,   5.0f), float2( 24.0f,  23.0f), float2( -3.0f,  41.0f), float2(-22.0f,  21.0f),
        float2(-37.0f,  -6.0f), float2(-19.0f, -20.0f), float2(  5.0f, -33.0f), float2( 31.0f, -29.0f)
    };

    const float bandWeights[3] = { longW, midW, chopW };
    const float effGeo = clamp(geoWaveScale, 0.0f, 1.5f);
    const float windEnergy = saturate(length(windXY) * 0.065f);
    const float swellBoost = lerp(0.84f, 1.16f, saturate(primaryEnergy * 0.25f));
    const float chopBoost = lerp(0.82f, 1.42f, windEnergy);

    float2 totalDispXY = float2(0.0f, 0.0f);
    float totalH = 0.0f;
    float2 totalSlope = float2(0.0f, 0.0f);
    float jXX = 0.0f;
    float jYY = 0.0f;
    float jXY = 0.0f;
    float maxPossibleH = 0.0f;
    float maxPossibleComp = 0.0f;

    [unroll]
    for (int i = 0; i < 24; ++i)
    {
        const int band = (i >> 3);
        const float bandW = bandWeights[band];
        if (bandW <= 1e-3f)
        {
            continue;
        }
        const float2 kVec = kIntVecs[i] * kBase;
        const float kMag = length(kVec);
        const float2 kDir = kVec / max(kMag, 1e-5f);

        const float cosHalf1 = saturate(dot(kDir, domDir1) * 0.5f + 0.5f);
        float spread = max(0.0f, pow(cosHalf1, spreadExp) - 0.025f) * (1.0f / 0.975f);
        if (crossSwell > 1e-3f)
        {
            const float cosHalf2 = saturate(dot(kDir, domDir2) * 0.5f + 0.5f);
            const float spread2 = max(0.0f, pow(cosHalf2, crossExp) - 0.025f) * (1.0f / 0.975f);
            spread = max(spread, spread2 * crossSwell * 0.85f);
        }
        if (spread <= 1e-4f)
        {
            continue;
        }

        const bool isChop = (band == 2);
        const float omega = sqrt(9.81f * kMag);
        const float baseA = 0.068f / pow(max(kMag, 0.11f), 0.90f);
        const float envW = isChop ? lerp(1.0f, groupEnv, 0.15f) : groupEnv;
        const float amp = baseA * bandW * spread * waveStrength * scaleMod * envW * (isChop ? chopBoost : swellBoost);
        const float phase = dot(kVec, worldXY) - omega * t + float(i) * 1.618f;
        float sP = 0.0f, cP = 1.0f;
        sincos(phase, sP, cP);

        totalH += amp * sP;
        maxPossibleH += amp;

        // Trochoidal Gerstner horizontal pinch scaled by weather/user steepness (capped to prevent mesh self-fold)
        const float steep = clamp((isChop ? 0.56f : 0.68f) * steepMul, 0.12f, 1.15f);
        const float qAmp = min(steep * amp, 0.12f / max(kMag, 1e-4f));
        totalDispXY += kDir * (qAmp * cP);

        // Exact 2x2 Jacobian horizontal compression partials d(D_xy)/d(x0, y0)
        const float jacW = isChop ? 2.45f : (band == 1 ? 1.55f : 1.05f);
        const float compAmp = (steep * jacW) * (amp * kMag);
        maxPossibleComp += compAmp;
        const float qkS = compAmp * sP;
        jXX -= qkS * (kDir.x * kDir.x);
        jYY -= qkS * (kDir.y * kDir.y);
        jXY -= qkS * (kDir.x * kDir.y);

        // Analytical Gerstner slope sharpened cleanly by crest pinch
        const float crestSharpen = 1.0f / max(1.0f - saturate(steep * kMag * amp * 1.55f) * sP, 0.50f);
        totalSlope += (amp * cP * crestSharpen) * kVec;
    }

    const float maxCapM = 0.85f * effGeo;
    const float outH = (effGeo > 1e-3f) ? (maxCapM * tanh((totalH * effGeo) / max(maxCapM, 1e-4f))) : 0.0f;
    const float xyCapM = 0.48f * effGeo;
    const float2 outXY = (effGeo > 1e-3f) ? (xyCapM * tanh((totalDispXY * effGeo) / max(xyCapM, 1e-4f))) : float2(0.0f, 0.0f);
    outDispXYZ = float3(outXY.x, outXY.y, outH);

    const float slopeDistFade = distFade * (1.0f - smoothstep(85.0f, 250.0f, dist));
    const float geoSlopeGain = lerp(0.68f, 1.48f, saturate(effGeo)) * lerp(0.85f, 1.25f, saturate(steepMul * 0.75f));
    const float2 rawSlope = totalSlope * slopeDistFade * geoSlopeGain;
    outSlopeXY = 0.66f * tanh(rawSlope / 0.66f);

    const float jTr = 0.5f * ((1.0f + jXX) + (1.0f + jYY));
    const float jDf = 0.5f * ((1.0f + jXX) - (1.0f + jYY));
    const float lambdaMin = jTr - sqrt(jDf * jDf + jXY * jXY);
    const float compression = max(0.0f, 1.0f - lambdaMin);
    const float crestDistFade = distFade * (1.0f - smoothstep(130.0f, 300.0f, dist));
    const float positiveCrestGate = smoothstep(0.0f, max(maxPossibleH * 0.22f, 0.03f), totalH);
    outFold01 = saturate(compression / max(maxPossibleComp * 0.52f, 0.05f)) * positiveCrestGate * crestDistFade;

    const float normH = saturate(totalH / max(maxPossibleH * 0.30f, 0.06f));
    const float waveEnergyScale = saturate(waveStrength * (0.72f + 0.45f * effGeo));
    outCrest01 = saturate((normH * 0.65f + outFold01 * 0.45f) * waveEnergyScale * crestDistFade);
}

float3 firedodoEvalRegionWaterWaveHeightAndSlope(
    float2 worldXY,
    float t,
    float2 w1Dir,
    float2 w2Dir,
    float2 windXY,
    float waveletScale,
    float waveStrength,
    float geoWaveScale,
    float dist)
{
    float3 dispXYZ;
    float2 slopeXY;
    float crest01;
    float fold01;
    firedodoEvalRegionWaterGerstner(
        worldXY, t, w1Dir, w2Dir, windXY, waveletScale, waveStrength, geoWaveScale, dist,
        uWaterWaveSpectralParams, uWaterWaveMotionParams,
        dispXYZ, slopeXY, crest01, fold01);
    return float3(dispXYZ.z, slopeXY.x, slopeXY.y);
}

float2 firedodoEvalRegionWaterWaveSlope(
    float2 worldXY,
    float t,
    float2 w1Dir,
    float2 w2Dir,
    float2 windXY,
    float waveletScale,
    float waveStrength,
    float dist)
{
    return firedodoEvalRegionWaterWaveHeightAndSlope(
        worldXY, t, w1Dir, w2Dir, windXY, waveletScale, waveStrength, uWaterDenseGridParams.w, dist).yz;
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
    float seaState,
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

    // Distance + screen-space normal-derivative Specular AA + sea-state roughness broadening (DLSS/SMAA shimmer-free)
    const float distRough = smoothstep(10.0f, 240.0f, dist) * 0.135f;
    const float seaRough = seaState * 0.055f;
    const float moonSoft = isMoonProfile ? 1.28f : 1.0f;
    const float alphaSharp = clamp((sqrt(0.0020f + specAaVar * 0.42f) + distRough * 0.35f + seaRough * 0.40f) * moonSoft, 0.036f, 0.30f);
    const float alphaBroad = clamp((sqrt(0.0220f + specAaVar * 0.62f) + distRough * 0.85f + seaRough * 0.80f) * moonSoft, 0.120f, 0.52f);

    const float D_sharp = firedodoWaterGgxD(NdotH, alphaSharp);
    const float G_sharp = firedodoWaterSmithG1(NdotV, alphaSharp) * firedodoWaterSmithG1(NdotL, alphaSharp);
    const float specSharp = (D_sharp * G_sharp) / max(4.0f * NdotV * NdotL, 0.04f);

    const float D_broad = firedodoWaterGgxD(NdotH, alphaBroad);
    const float G_broad = firedodoWaterSmithG1(NdotV, alphaBroad) * firedodoWaterSmithG1(NdotL, alphaBroad);
    const float specBroad = (D_broad * G_broad) / max(4.0f * NdotV * NdotL, 0.06f);

    // Balance crisp individual wave-facet sparkles (sharp lobe) with cohesive glitter path (broad lobe)
    const float sharpGain = isMoonProfile ? 0.16f : 0.34f;
    const float broadGain = isMoonProfile ? 0.52f : 0.44f;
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
#endif
    float t = uCameraOriginAndTime.w;
    float2 worldXY = input.worldCamRel.xy + uCameraOriginAndTime.xy;
    // Region Water 9C Step 2: Coarse outer 9x9 grid discards strictly inside the dense grid's Chebyshev box
    // max(|dx|, |dy|) < halfExtent so there are zero corner gaps and zero double alpha blending!
    if (((uPunctualAndWaveBCounts.w & 536870912u) != 0u) && (uMaterialParams.x <= 0.5f) && (uWaterDenseGridParams.z > 4.0f))
    {
        const float cheb = max(abs(worldXY.x - uWaterDenseGridParams.x), abs(worldXY.y - uWaterDenseGridParams.y));
        if (cheb < uWaterDenseGridParams.z - 0.04f)
        {
            discard;
        }
    }
    // R80 (A10): Drive water wave scroll directions and normal scale from EEP LLSettingsWater.
    // When Weather/Enhanced EEP waves are active, use monotonic/frozen wavePhaseTimeSec and gently scale ripple frequency with spectral band tilt.
    const bool waterWavesActive = (uWeatherWaterAndWaveParams.x > 1e-3f);
    const float activeWaveT = waterWavesActive ? uWaterWaveMotionParams.x : t;
    const float bandTilt = saturate((uWaterWaveSpectralParams.z - uWaterWaveSpectralParams.x + 1.2f) / 2.4f);
    const float waveUvFreqMul = lerp(1.0f, lerp(0.76f, 1.38f, bandTilt), saturate(uWeatherWaterAndWaveParams.x * 2.0f));
    const float2 w1Dir = clamp(uEepWaterWaveDirs.xy, -20.0f, 20.0f);
    const float2 w2Dir = clamp(uEepWaterWaveDirs.zw, -20.0f, 20.0f);
    const float3 nScale = max(float3(uEepWaterNormalAndFresnel.xy, uEepWaterRefractAndBlur.x), float3(0.05f, 0.05f, 0.05f));
    // Lagrangian rest-coordinate lock: eliminates texture swimming/sliding over horizontally displaced 3D waves!
    const float vsDenseW = saturate(input.color.b);
    const float2 restWorldXY = (vsDenseW > 1e-3f) ? lerp(worldXY, input.uv, vsDenseW) : worldXY;
    const float2 uvScale0 = (0.090f / nScale.xy) * waveUvFreqMul;
    const float2 uvScale1 = (0.190f / float2(nScale.y, nScale.z)) * waveUvFreqMul;
    const float2 uvScale2 = (0.420f / nScale.xz) * waveUvFreqMul;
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
    if ((uPunctualAndWaveBCounts.w & 4u) != 0u)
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

    float invDist = rsqrt(max(distSq, 1e-8f));
    float dist = distSq * invDist;
    float3 V = -input.worldCamRel * invDist;
    float waveFade = saturate(1.0f - dist * 0.0012f);
    float2 rippleXY = (n0 * 0.45f + n1 * 0.35f + n2 * 0.20f) * (0.30f + 0.48f * waveFade);
    const float grazingSwellFade = smoothstep(0.03f, 0.24f, abs(V.z));
    float2 swellSlope = float2(0.0f, 0.0f);
    float waveCrest01 = 0.0f;
    float psFoldNow = 0.0f;
    const bool fftOceanActive = (uWaterGlintAndFftParams.z > 0.5f) && waterWavesActive;
#ifdef FIREDODO_SM66_BINDLESS
    if (fftOceanActive)
    {
        // 3-Cascade JONSWAP/TMA GPU Compute FFT Ocean (SRV 8192u, 6 slices, 5 hardware mipmaps):
        // Samples synced multi-scale analytical slopes (184m swell, 47m wind-wave, 11m chop/capillary)
        // in Lagrangian rest coordinates so normals stay locked to 3D crests and mip-filter cleanly to horizon!
        Texture2DArray<float4> oceanFft = ResourceDescriptorHeap[uSrvHeapFrameBase + 8192u];
        SamplerState oceanWrapSamp = SamplerDescriptorHeap[firedodoSamplerBankBase() + 0u];
        const float2 fftUv0 = restWorldXY * (1.0f / 184.0f);
        const float2 fftUv1 = restWorldXY * (1.0f / 47.0f);
        const float2 fftUv2 = restWorldXY * (1.0f / 11.0f);
        const float4 fD0 = oceanFft.Sample(oceanWrapSamp, float3(fftUv0, 0.0f));
        const float4 fD1 = oceanFft.Sample(oceanWrapSamp, float3(fftUv1, 1.0f));
        const float4 fD2 = oceanFft.Sample(oceanWrapSamp, float3(fftUv2, 2.0f));
        const float4 fS0 = oceanFft.Sample(oceanWrapSamp, float3(fftUv0, 3.0f));
        const float4 fS1 = oceanFft.Sample(oceanWrapSamp, float3(fftUv1, 4.0f));
        const float4 fS2 = oceanFft.Sample(oceanWrapSamp, float3(fftUv2, 5.0f));

        // True geometric surface normal of z = H(x,y) is (-dH/dx, -dH/dy, 1)
        const float fftDistFade = 1.0f - smoothstep(220.0f, 640.0f, dist);
        const float fftSlopeGain = lerp(0.75f, 1.32f, saturate(uWaterDenseGridParams.w));
        const float2 rawFftSlope = -(fS0.xy + fS1.xy + fS2.xy * 0.90f) * (fftSlopeGain * fftDistFade);
        swellSlope = 0.78f * tanh(rawFftSlope / 0.78f) * grazingSwellFade;

        // Keep fine EEP detail micro-ripples subtle so synced FFT capillary/chop normals drive the surface!
        rippleXY = rippleXY * 0.28f;

        const float fftDispZ = fD0.z + fD1.z + fD2.z;
        const float c0 = max(0.0f, 1.0f - fD0.w) * 0.68f + max(0.0f, 1.0f - fS0.w) * 0.22f;
        const float c1 = max(0.0f, 1.0f - fD1.w) * 1.05f + max(0.0f, 1.0f - fS1.w) * 0.35f;
        const float c2 = max(0.0f, 1.0f - fD2.w) * 0.72f + max(0.0f, 1.0f - fS2.w) * 0.25f;
        const float crestElevGate = smoothstep(-0.02f, 0.22f, fftDispZ);
        psFoldNow = saturate((c0 + c1 + c2) * 0.72f) * crestElevGate * (1.0f - smoothstep(140.0f, 340.0f, dist));
        waveCrest01 = saturate((smoothstep(0.02f, 0.42f, fftDispZ) * 0.68f + psFoldNow * 0.42f) * fftDistFade);
    }
    else
#endif
    {
        float3 gerstnerDispUnused = float3(0.0f, 0.0f, 0.0f);
        float2 gerstnerSlope = float2(0.0f, 0.0f);
        firedodoEvalRegionWaterGerstner(
            restWorldXY,
            activeWaveT,
            w1Dir,
            w2Dir,
            uWeatherWindAndFrontParams.xy,
            nScale.x,
            uWeatherWaterAndWaveParams.x,
            uWaterDenseGridParams.w,
            dist,
            uWaterWaveSpectralParams,
            uWaterWaveMotionParams,
            gerstnerDispUnused,
            gerstnerSlope,
            waveCrest01,
            psFoldNow);
        swellSlope = -gerstnerSlope * grazingSwellFade;
    }
    const float2 rainRingSlope = firedodoEvalWaterRainRipples(
        restWorldXY,
        uWeatherWaterAndWaveParams.w,
        uWeatherWaterAndWaveParams.z,
        dist);
    rippleXY += swellSlope + rainRingSlope;
    const float regionWaterZ = firedodoResolveWaterHeightAtWorldXY(worldXY);
    const float waterSurfCamRelZ = regionWaterZ - uCameraOriginAndTime.z;
    const bool camInDryExcl = isCameraInWaterExclusion();
    float3 waterFogLin = float3(0.0f, 0.0f, 0.0f);
    float kdUw = 0.0f, kdAbove = 0.0f, waterKs = 0.0f, waterE0 = 0.0f;
    bool rawCamUw = false;
    firedodoResolveStockWaterFogParams(waterFogLin, kdUw, kdAbove, waterKs, waterE0, rawCamUw);
    bool isUnderwaterView = !camInDryExcl && rawCamUw && (uCameraOriginAndTime.z < regionWaterZ + 0.05f);
    float3 N = normalize(float3(rippleXY.x, rippleXY.y, isUnderwaterView ? -1.0f : 1.0f));
    if (!isUnderwaterView)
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
        const float maxReflBlend = isPersonalWeatherWater ? 0.76f : 0.42f;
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
        skyRefl = lerp(skyRefl, wcCol, wcMask * min(0.62f, cloudCov * 0.75f));
    }

    const float windSpeedMsGlobal = length(uWeatherWindAndFrontParams.xy);
)") + std::string(R"(
    const float2 windDirGlobal = (windSpeedMsGlobal > 0.05f)
        ? (uWeatherWindAndFrontParams.xy / windSpeedMsGlobal)
        : normalize(w1Dir + float2(1e-4f, 0.0f));
    const float windBeaufortGlobal = smoothstep(2.6f, 14.0f, windSpeedMsGlobal);
    const float rainLiftGlobal = sqrt(windBeaufortGlobal);
    const float seaStateGlobal = saturate(rainLiftGlobal * 0.68f + (rainLiftGlobal * saturate(uWeatherWaterAndWaveParams.x)) * 0.32f);

    // Evaluate water direct shadow factor once (shared by Sun/Moon glint and 3D-shaded breaking foam)
    const float waterNdotL = saturate(abs(dot(N, L)));
    float waterShadowVis = 1.0f;
    if (waterNdotL > 1e-4f)
    {
        float3 waterShadowOff = float3(0.0f, 0.0f, 0.025f) + L * 0.015f;
        waterShadowVis = computeDirectionalShadowFactorCsm(input.worldCamRel, waterShadowOff, input.shadowPosCS, waterNdotL, 0.0f, input.positionCS.xy);
        waterShadowVis *= firedodoEvalCloudShadowFactor(input.worldCamRel, L);
    }

    float3 sunGlintLin = float3(0.0f, 0.0f, 0.0f);
    const bool realisticGlintActive = (uWaterGlintAndFftParams.w > 0.5f);
    if (realisticGlintActive)
    {
        // Setting-gated physically based GGX Sun & Moon glitter path (RenderWaterSunGlint)
        const float3 dNdx = ddx(N);
        const float3 dNdy = ddy(N);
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
                N, V, L, sunLinCol, waterShadowVis, specAaVar, dist, seaStateGlobal, sunGlintScale, false);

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
                            N, V, moonDir, moonLinCol, moonCloudVis, specAaVar, dist, seaStateGlobal, moonGlintScale * twilightW, true);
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
                N, V, L, moonLinCol, waterShadowVis, specAaVar, dist, seaStateGlobal, moonGlintScale, true);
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
    if ((uPunctualAndWaveBCounts.w & 2u) != 0u)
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

            const float rawD = sceneDepthTex.Load(int3(currPx, 0));
            const bool isSkyDepth = revZ ? (rawD <= 1e-6f) : (rawD >= 0.999999f);
            float waterThickness = 64.0f;
            float3 scenePos = float3(0.0f, 0.0f, 0.0f);
            if (!isSkyDepth)
            {
                scenePos = reconstructWaterScenePosCamRel(screenUv, rawD);
                waterThickness = max(length(scenePos) - dist, 0.0f);
            }

            float opaqueWaterThickness = waterThickness;
            bool isShoreSkyDepth = isSkyDepth;
            float3 shoreScenePos = scenePos;
            if (((uEepCelestialAndWaterFlags.w & 16u) != 0u) || ((uPunctualAndWaveBCounts.w & 2048u) != 0u))
            {
                Texture2D<float> opaqueShoreDepthTex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8227u];
                const float rawShoreD = opaqueShoreDepthTex.Load(int3(currPx, 0));
                isShoreSkyDepth = revZ ? (rawShoreD <= 1e-6f) : (rawShoreD >= 0.999999f);
                opaqueWaterThickness = 64.0f;
                if (!isShoreSkyDepth)
                {
                    shoreScenePos = reconstructWaterScenePosCamRel(screenUv, rawShoreD);
                    opaqueWaterThickness = max(length(shoreScenePos) - dist, 0.0f);
                }
            }
            const float shoreDepthZ = isShoreSkyDepth ? 64.0f : max(input.worldCamRel.z - shoreScenePos.z, 0.0f);

            const float shoreFade = isUnderwaterView ? 1.0f : smoothstep(0.0f, 0.35f, opaqueWaterThickness);
            if (shoreFade <= 1e-4f)
            {
                return float4(0.0f, 0.0f, 0.0f, 0.0f);
            }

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
                candPos = reconstructWaterScenePosCamRel(refractedUv, nearestRawD);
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
            float3 dummyIrr = float3(0.0f, 0.0f, 0.0f);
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
                    if (!isUnderwaterView && cubeDir.z < 0.02f)
                    {
                        cubeDir = normalize(float3(cubeDir.x, cubeDir.y, 0.02f));
                    }
                    const float3 cRad = max(0.0f, firedodoSampleReflProbeCubeLevel(cubeDir, 0.25f).rgb);
                    envReflLin = lerp(envReflLin, cRad, pW);
                }
            }
            if (uPunctualAndWaveBCounts.z > 0u)
            {
                firedodoEvaluateBindlessMultiProbes(
                    input.worldCamRel, Rrefl, float3(0.0f, 0.0f, 1.0f), 0.05f, 1.0f, false, dummyIrr, envReflLin, dummyIrr);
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
                            const float3 hitScenePos = reconstructWaterScenePosCamRel(hitUv, hitSceneD);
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
                if (((uPunctualAndWaveBCounts.w & 32768u) != 0u) &&
                    ((refractValid && !nearestIsSky) || (!refractValid && !isSkyDepth)))
                {
                    const float3 seabedCamRel = (refractValid && !nearestIsSky) ? candPos : scenePos;
                    const float waterSurfWorldZ = input.worldCamRel.z + uCameraOriginAndTime.z;
                    const float3 seabedWorldPos = seabedCamRel + uCameraOriginAndTime.xyz;
                    const float seabedShadowVis =
                        computeDirectionalShadowFactorCsm(
                            seabedCamRel, float3(0.0f, 0.0f, 0.04f), input.shadowPosCS, max(L.z, 0.25f), 0.0f, input.positionCS.xy) *
                        firedodoEvalCloudShadowFactor(seabedCamRel, L);
                    const float3 seabedCaustics = firedodoEvalWaterCausticsLinear(
                        seabedWorldPos, waterSurfWorldZ, false, seabedShadowVis);
                    const float3 causticsProxy = clamp(refractedSceneLin * 1.35f + 0.08f, 0.08f, 1.35f);
                    refractedSceneForWater += seabedCaustics * causticsProxy;
                }
                // Stock waterFogF.glsl + waterHazeF.glsl: 0.0343446024 * kdAbove Beer-Lambert + stock waterFogLin * L in-scatter
                float3 underwaterBodyLin = firedodoApplyStockWaterFogStepLinear(
                    refractedSceneForWater, optThickness, rayDirZ, waterFogLin, kdAbove, waterKs, 0.0f, true);
                const float nativeReflectance = clamp(0.05f + 0.92f * pow(1.0f - NdotV, 3.6f), 0.05f, 0.97f);
                const float reflectionWeight = firedodoAboveWaterReflectionWeight(NdotV, nativeReflectance);

                // Wave-crest subsurface scattering (emerald/turquoise backlit translucency through thin 3D wave peaks)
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
                // ================================================================================
                // AAA Physically Based Two-Layer Ocean Foam (Persistent Ping-Pong Sim + Lacy RGBA8)
                //   Layer 1 (Subsurface Aerated Bubbles): composited into underwaterBodyLin BEFORE
                //     Fresnel reflection & glint so glossy water still reflects over rising bubbles.
                //   Layer 2 (Matte Whitecap Core + Sharp Lacy Webbing): composited AFTER reflection
                //     with 3D foam micro-normals, shadowVis, backlit SSS, and PBR specular masking.
                // ================================================================================
                const float shoreFoamStr = clamp(uWaterTerrainHeightParams.w, 0.0f, 1.5f);
                const float effShoreDepth = lerp(shoreDepthZ, opaqueWaterThickness, 0.22f);
                const float2 windDir = windDirGlobal;
                const float seaState = seaStateGlobal;
                const float whitecapGain = saturate(shoreFoamStr) * smoothstep(0.04f, 0.88f, seaState);

                // Sample persistent 512x512 RG16F ping-pong foam sim (SRV 8193u: .r=fresh core, .g=advected lacy trail)
                float simCore = 0.0f;
                float simTrail = 0.0f;
                float simCoverage = 0.0f;
#ifdef FIREDODO_SM66_BINDLESS
                if (uWaterFoamSimParams.z > 1e-6f && uWaterFoamSimParams.w > 1e-3f)
                {
                    const float2 foamSimUv = (worldXY - uWaterFoamSimParams.xy) * uWaterFoamSimParams.z + 0.5f;
                    const float boxFade =
                        smoothstep(0.015f, 0.10f, foamSimUv.x) * smoothstep(0.015f, 0.10f, foamSimUv.y) *
                        smoothstep(0.015f, 0.10f, 1.0f - foamSimUv.x) * smoothstep(0.015f, 0.10f, 1.0f - foamSimUv.y);
                    if (boxFade > 1e-4f)
                    {
                        Texture2D<float2> foamSimTex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8193u];
                        SamplerState foamSimSamp = SamplerDescriptorHeap[firedodoSamplerBankBase() + 8u];
                        const float2 simVal = foamSimTex.SampleLevel(foamSimSamp, foamSimUv, 0.0f);
                        simCoverage = boxFade * saturate(uWaterFoamSimParams.w);
                        simCore = max(simVal.r, 0.0f);
                        simTrail = max(simVal.g, 0.0f);
                    }
                }
                const float analyticFoldNow = lerp(psFoldNow, input.color.r, vsDenseW);
                const float analyticFoldLag = lerp(psFoldNow * 0.45f, input.color.g, vsDenseW);
#else
                const float analyticFoldNow = psFoldNow;
                const float analyticFoldLag = psFoldNow * 0.45f;
#endif
                // Smooth handoff between persistent GPU ping-pong sim (0..80m) and analytic far-field Jacobian (80..220m)
                const float farThresh = lerp(0.60f, 0.36f, seaState);
                const float farCore = smoothstep(farThresh, farThresh + 0.34f, analyticFoldNow) * whitecapGain;
                const float farTrail = smoothstep(farThresh - 0.08f, farThresh + 0.36f, max(analyticFoldNow * 0.72f, analyticFoldLag)) * whitecapGain * 0.72f;
                const float effCoreField = lerp(farCore, max(simCore, farCore * 0.45f), simCoverage);
                const float effTrailField = lerp(farTrail, max(simTrail, farTrail * 0.40f), simCoverage);

                const bool wantShoreFoam = (shoreFoamStr > 1e-3f && effShoreDepth < 1.35f);
                const bool wantCrestFoam = ((effCoreField > 0.015f || effTrailField > 0.015f) && dist < 210.0f);

                float subBubbleMask = 0.0f;
                float surfaceFoamAlpha = 0.0f;
                float foamCoreWeight = 0.0f;
                float3 foamNormal = N;
                float foamMicroHeight = 0.5f;

                if (wantShoreFoam || wantCrestFoam)
                {
                    // Sample 4-channel RGBA8 lacy sea-foam (SRV 8220u) in LAGRANGIAN rest coordinates
                    // with subtle windrow elongation & fine crisp scales (~2.3m macro lace + ~0.92m fine web)!
                    const float2 perpWind = float2(-windDir.y, windDir.x);
                    const float2 foamRest = restWorldXY + rippleXY * 0.16f;
                    const float2 windAligned = float2(dot(foamRest, windDir) * 0.72f, dot(foamRest, perpWind) * 1.18f);
                    const float2x2 rot37 = float2x2(0.80f, -0.60f, 0.60f, 0.80f);
                    const float2 foamUvA = windAligned * 0.42f - float2(activeWaveT * 0.014f, 0.0f);
                    const float2 foamUvB = mul(rot37, foamRest) * 1.05f + float2(0.37f, 0.61f) - windDir * (activeWaveT * 0.022f);
                    const float2 foamUvC = foamRest * 0.18f + float2(0.19f, 0.83f);
#ifdef FIREDODO_SM66_BINDLESS
                    Texture2D<float4> waterFoamTex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8220u];
                    SamplerState waterFoamSamp = SamplerDescriptorHeap[firedodoSamplerBankBase() + 0u];
                    const float4 fA = waterFoamTex.Sample(waterFoamSamp, foamUvA);
                    const float4 fB = waterFoamTex.Sample(waterFoamSamp, foamUvB);
                    const float4 fC = waterFoamTex.Sample(waterFoamSamp, foamUvC);
                    // 3D foam micro-normal finite-difference from height channel (.a) on near/mid water
                    float foamHx = 0.0f;
                    float foamHy = 0.0f;
                    if (dist < 48.0f)
                    {
                        const float hStep = 0.0085f;
                        const float hR = waterFoamTex.Sample(waterFoamSamp, foamUvA + float2(hStep, 0.0f)).a;
                        const float hU = waterFoamTex.Sample(waterFoamSamp, foamUvA + float2(0.0f, hStep)).a;
                        const float nearBumpFade = 1.0f - smoothstep(18.0f, 48.0f, dist);
                        foamHx = (fA.a - hR) * (1.85f * nearBumpFade);
                        foamHy = (fA.a - hU) * (1.85f * nearBumpFade);
                    }
#else
                    const float nA = skyValueNoise(foamUvA * 6.0f);
                    const float nB = skyValueNoise(foamUvB * 6.0f);
                    const float nC = skyValueNoise(foamUvC * 6.0f);
                    const float4 fA = float4(nA, nA, nA, nA);
                    const float4 fB = float4(nB, nB, nB, nB);
                    const float4 fC = float4(nC, nC, nC, nC);
                    const float foamHx = 0.0f;
                    const float foamHy = 0.0f;
#endif
                    // Multi-channel sea-foam synthesis:
                    //   texCore: billowy dense whitecap mass (.r) modulated by macro breakup (.r of fC)
                    //   texLace: razor-crisp curved cellular webbing (.g) with sharp dark open holes
                    //   texMicro: fine organic froth erosion (.b)
                    const float texCore = saturate((fA.r * 0.56f + fB.r * 0.44f) * (0.72f + 0.36f * fC.r));
                    const float texLace = saturate(max(fA.g * 0.90f, fB.g * 0.76f) * (0.58f + 0.42f * fB.b) * (0.76f + 0.34f * fC.r));
                    const float texMicro = saturate(fA.b * 0.45f + fB.b * 0.55f);
                    foamMicroHeight = saturate(fA.a * 0.62f + fB.a * 0.38f);
                    foamNormal = normalize(N + float3(
                        foamHx * windDir.x + foamHy * perpWind.x,
                        foamHx * windDir.y + foamHy * perpWind.y,
                        0.0f));

                    const float crestDistFade = 1.0f - smoothstep(95.0f, 210.0f, dist);
                    const float deepMask = smoothstep(0.28f, 1.35f, effShoreDepth);

                    // Layer 1: Subsurface milky-aquamarine aerated bubble cloud (UNDER glossy Fresnel surface!)
                    const float subField = saturate(effTrailField * 0.92f + effCoreField * 0.58f);
                    const float subCloud = smoothstep(0.08f, 0.76f, fC.r * 0.52f + texCore * 0.48f);
                    subBubbleMask = saturate(subField * subCloud * crestDistFade * (0.38f + 0.24f * deepMask));

                    // Layer 2A: Dense frothy breaking whitecap core (reaches ~90% crisp matte opacity in breaking crest!)
                    const float coreMask = saturate(effCoreField * crestDistFade);
                    const float coreErodeLo = saturate(0.84f - coreMask * 0.78f);
                    const float coreErodeHi = saturate(coreErodeLo + 0.17f);
                    const float denseWhitecap = smoothstep(coreErodeLo, coreErodeHi, texCore * 0.80f + texMicro * 0.28f)
                                              * smoothstep(0.04f, 0.28f, coreMask);

                    // Layer 2B: Delicate trailing cellular foam lace (sharp interconnected filaments over dark water!)
                    const float trailMask = saturate(effTrailField * crestDistFade);
                    const float laceErodeLo = saturate(0.82f - trailMask * 0.74f);
                    const float laceErodeHi = saturate(laceErodeLo + 0.14f);
                    const float lacyTrail = smoothstep(laceErodeLo, laceErodeHi, texLace * 0.88f + texMicro * 0.18f)
                                          * smoothstep(0.03f, 0.22f, trailMask) * 0.86f;

                    // Layer 2C: Crisp shoreline contact & lacy swash surf
                    float shoreSurface = 0.0f;
                    if (wantShoreFoam)
                    {
                        const float lapWave = 0.52f + 0.48f * sin(effShoreDepth * 13.5f - activeWaveT * 2.0f + fC.r * 5.2f);
                        const float edgeContact = (1.0f - smoothstep(0.015f, 0.18f, effShoreDepth)) * (0.68f + 0.32f * texCore);
                        const float swashBand = (1.0f - smoothstep(0.05f, 1.05f, effShoreDepth)) * smoothstep(0.004f, 0.05f, effShoreDepth);
                        const float swashLace = smoothstep(0.28f, 0.66f, max(texLace * 1.05f, texCore * 0.72f));
                        shoreSurface = saturate((edgeContact * 0.86f + swashBand * swashLace * lapWave * 0.92f)
                                                * shoreFoamStr * (0.64f + 0.36f * seaState));
                        subBubbleMask = max(subBubbleMask, swashBand * subCloud * saturate(shoreFoamStr) * 0.36f);
                    }

                    foamCoreWeight = saturate(max(denseWhitecap, shoreSurface * 0.75f));
                    surfaceFoamAlpha = saturate(max(max(denseWhitecap * 0.92f, lacyTrail * 0.82f), shoreSurface * 0.90f));
                }

                // Composite Layer 1 (underwater aerated bubble veil) INTO underwaterBodyLin BEFORE Fresnel!
                if (subBubbleMask > 1e-3f)
                {
                    const float3 bubbleScatterCol =
                        lerp(max(waterFogLin * 1.45f, float3(0.025f, 0.10f, 0.13f)),
                             (sunLinSss * (0.42f * (0.35f + 0.65f * waterShadowVis) + 0.25f * backLitSun) + skyLinSss * 0.36f) * float3(0.50f, 0.82f, 0.86f),
                             0.58f);
                    underwaterBodyLin = lerp(underwaterBodyLin, max(underwaterBodyLin, bubbleScatterCol), subBubbleMask * shoreFade);
                }

                // Composite glossy water Fresnel reflection + Sun/Moon Glint (energy-masked by matte surface foam!)
                const float matteFoamMask = 1.0f - surfaceFoamAlpha * 0.92f;
                waterRtReflWeight = reflectionWeight * shoreFade * matteFoamMask;
                hdrOut = lerp(underwaterBodyLin, finalReflLin, reflectionWeight * shoreFade) +
                         (sunGlintLin * matteFoamMask + punctualWaterLin) * shoreFade;

                // Composite Layer 2 (Matte 3D-Shaded Surface Foam & Sharp Lacy Webbing OVER glossy water!)
                if (surfaceFoamAlpha > 1e-3f)
                {
                    // Real 3D micro-normal wrap diffuse + CSM/cloud shadows + sky hemisphere + backlit crest SSS!
                    const float foamWrapNdotL = saturate((dot(foamNormal, L) + 0.35f) / 1.35f);
                    const float foamUpHemisphere = 0.55f + 0.45f * saturate(foamNormal.z);
                    const float cloudDim = 1.0f - saturate(max(cloudCov, uWeatherCloudMapParams.w)) * 0.45f;
                    const float3 directFoamLin = sunLinSss * (max(L.z, 0.05f) * foamWrapNdotL * (0.18f + 0.82f * waterShadowVis) * (0.95f * cloudDim));
                    const float3 skyFoamLin = skyLinSss * (0.52f * foamUpHemisphere);
                    const float3 ambFoamLin = firedodoSrgbToLinearRgb(clamp(uEepAmbientColorAndProbeAmb.xyz, 0.0f, 2.5f)) * (0.34f * waterSkyHdrScale);
                    // Backlit foam crest translucency (thin lace & breaking lip glow warm-cream in low sun)
                    const float3 foamSssLin = sunLinSss * (0.28f * backLitSun * (0.35f + 0.65f * waterShadowVis) * (1.0f - foamCoreWeight * 0.45f));
                    const float waterLuma = max(dot(hdrOut, float3(0.2126f, 0.7152f, 0.0722f)), 0.012f);
                    const float3 contrastFloorLin = float3(0.84f, 0.90f, 0.94f) * (waterLuma * 1.15f + 0.010f * max(waterSkyHdrScale, 0.35f));

                    // Thick dense breaking core is creamy bright white; thinner lacy edges pick up cool ocean tint
                    const float3 foamAlbedo = lerp(float3(0.76f, 0.87f, 0.92f), float3(0.95f, 0.97f, 0.98f), saturate(foamCoreWeight * 0.85f + foamMicroHeight * 0.30f));
                    const float3 litFoamLin = max((directFoamLin + skyFoamLin + ambFoamLin + foamSssLin) * foamAlbedo, contrastFloorLin)
                                            + lightningWaterReflLin * 0.42f;
                    hdrOut = lerp(hdrOut, litFoamLin, saturate(surfaceFoamAlpha * shoreFade));
                }
                if (dist > 8.0f)
                {
                    const float airFogDist = max(dist - 8.0f, 0.0f);
                    const float airFog = saturate(1.0f - exp(-airFogDist * 0.0014f * clamp(uEepSkyHorizonAndHaze.w, 0.25f, 2.5f)));
                    const float3 airHazeLin = firedodoSrgbToLinearRgb(clamp(uEepSkyHorizonAndHaze.xyz, 0.0f, 5.0f)) * waterSkyHdrScale;
                    hdrOut = lerp(hdrOut, airHazeLin, airFog * 0.42f * shoreFade);
                    waterRtReflWeight *= saturate(1.0f - airFog * 0.42f * shoreFade);
                }
#if defined(FIREDODO_SM66_BINDLESS) && defined(FIREDODO_HDR_WORLD_RTV)
                hdrOut = firedodoApplyVolFogFroxel3dLinear(hdrOut, input.positionCS.xy, dist, shoreFade);
#endif
            }

#ifdef FIREDODO_HDR_WORLD_RTV
            // Stamp water coverage into unified log-domain optical depth (UAV 8223u) so PSDxrHdrComposite
            // never stamps raw 1-spp underwater seabed / dock-piling DXR deltas on top of the water surface.
            if (uDxrPhase2Params.y > 0.5f && ((uPassModeAndFlags & 262144u) == 0u) && shoreFade > 0.004f)
            {
                const uint waterTauQ = min(uint(-log(max(1.0f - saturate(shoreFade), 1e-4f)) * 4096.0f + 0.5f), 40960u);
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
            return float4(firedodoSanitizeHdrRgb(hdrOut), shoreFade);
#elif defined(FIREDODO_SDR_WORLD_RTV)
            return float4(firedodoSdrDecodeRgb(firedodoLinearToSrgbRgb(hdrOut)), shoreFade);
#else
            return float4(firedodoLinearToSrgbRgb(hdrOut), shoreFade);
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
        const float reflectionWeight = firedodoAboveWaterReflectionWeight(NdotV, fresnel * 0.94f);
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
VS3DOut firedodoDisplaceWaterVertex(VS3DIn input)
{
    VS3DOut o = VSLitMeshMain(input);
    // Preserve undisplaced Lagrangian rest coordinate in o.uv for PSWaterMain (eliminates foam/normal sliding!)
    const float2 restWorldXY = o.worldCamRel.xy + uCameraOriginAndTime.xy;
    o.uv = restWorldXY;
    // Pack vertex-locked 2x2 Jacobian folding (foldNow, foldLag, denseWeight, dispMask) into o.color
    // (VS3DOut::color is unused by PSWaterMain; defaults to 0 on outer coarse grid -> analytic PS fallback).
    o.color = float4(0.0f, 0.0f, 0.0f, 0.0f);
#ifdef FIREDODO_SM66_BINDLESS
    const float denseTag = gDrawPackets[o.drawPktIdx].materialParams.x;
#else
    const float denseTag = uMaterialParams.x;
#endif
    // Region Water 9C Step 2-3 & AAA FFT Ocean: Dense geometric wave displacement with Chebyshev boundary flatten,
    // shallow-water terrain height damping (SRV 8255u), near-camera calming, and 2x2 Jacobian folding.
    if (((uPunctualAndWaveBCounts.w & 536870912u) != 0u) &&
        (denseTag > 0.5f) &&
        (uWaterDenseGridParams.z > 4.0f) &&
        (uWeatherWaterAndWaveParams.x > 1e-3f))
    {
        const float2 worldXY = restWorldXY;
        const float halfExt = uWaterDenseGridParams.z;
        const float cheb = max(abs(worldXY.x - uWaterDenseGridParams.x), abs(worldXY.y - uWaterDenseGridParams.y));
        const float chebFade = 1.0f - smoothstep(max(halfExt - 14.0f, 4.0f), max(halfExt - 1.25f, 6.0f), cheb);
        if (chebFade > 1e-4f)
        {
            const float2 w1Dir = clamp(uEepWaterWaveDirs.xy, -20.0f, 20.0f);
            const float2 w2Dir = clamp(uEepWaterWaveDirs.zw, -20.0f, 20.0f);
            const float nScaleX = max(uEepWaterNormalAndFresnel.x, 0.05f);
            const float camDist = length(o.worldCamRel);
            const float windSpd = length(uWeatherWindAndFrontParams.xy);
            const float2 windDir = (windSpd > 0.05f)
                ? (uWeatherWindAndFrontParams.xy / windSpd)
                : normalize(w1Dir + float2(1e-4f, 0.0f));
            float3 waveDispXYZ = float3(0.0f, 0.0f, 0.0f);
            float foldNow = 0.0f;
            float foldLag = 0.0f;
#ifdef FIREDODO_SM66_BINDLESS
            if (uWaterGlintAndFftParams.z > 0.5f)
            {
                // 3-Cascade JONSWAP/TMA GPU Compute FFT Ocean vertex displacement (SRV 8192u, slices 0..2)
                Texture2DArray<float4> oceanFft = ResourceDescriptorHeap[uSrvHeapFrameBase + 8192u];
                SamplerState oceanWrapSamp = SamplerDescriptorHeap[firedodoSamplerBankBase() + 0u];
                const float4 d0 = oceanFft.SampleLevel(oceanWrapSamp, float3(worldXY * (1.0f / 184.0f), 0.0f), 0.0f);
                const float4 d1 = oceanFft.SampleLevel(oceanWrapSamp, float3(worldXY * (1.0f / 47.0f), 1.0f), 0.0f);
                const float4 d2 = oceanFft.SampleLevel(oceanWrapSamp, float3(worldXY * (1.0f / 11.0f), 2.0f), 0.0f);
                const float effGeo = clamp(uWaterDenseGridParams.w, 0.0f, 1.5f);
                const float distFade = 1.0f - smoothstep(140.0f, 420.0f, camDist);
                const float3 rawDisp = (d0.xyz + d1.xyz + d2.xyz * 0.65f) * (effGeo * distFade);
                const float maxCapZ = max(1.15f * effGeo, 1e-4f);
                const float maxCapXY = max(0.62f * effGeo, 1e-4f);
                waveDispXYZ = float3(
                    maxCapXY * tanh(rawDisp.x / maxCapXY),
                    maxCapXY * tanh(rawDisp.y / maxCapXY),
                    maxCapZ * tanh(rawDisp.z / maxCapZ));
                const float fftComp = max(0.0f, 1.0f - d0.w) * 0.68f + max(0.0f, 1.0f - d1.w) * 1.05f + max(0.0f, 1.0f - d2.w) * 0.72f;
                foldNow = saturate(fftComp * 0.72f) * smoothstep(-0.02f, 0.22f, d0.z + d1.z + d2.z);
                foldLag = foldNow * 0.55f;
            }
            else
#endif
            {
                float2 waveSlopeUnused = float2(0.0f, 0.0f);
                float waveCrestUnused = 0.0f;
                const float activeWaveT = uWaterWaveMotionParams.x;
                firedodoEvalRegionWaterGerstner(
                    worldXY,
                    activeWaveT,
                    w1Dir,
                    w2Dir,
                    uWeatherWindAndFrontParams.xy,
                    nScaleX,
                    uWeatherWaterAndWaveParams.x,
                    uWaterDenseGridParams.w,
                    camDist,
                    uWaterWaveSpectralParams,
                    uWaterWaveMotionParams,
                    waveDispXYZ,
                    waveSlopeUnused,
                    waveCrestUnused,
                    foldNow);

                // Delayed wind-advected Jacobian sample (t - 0.72s) for fallback mode when ping-pong foam sim is off
                if (windSpd > 2.5f)
                {
                    float3 dispLagUnused = float3(0.0f, 0.0f, 0.0f);
                    float2 slopeLagUnused = float2(0.0f, 0.0f);
                    float crestLagUnused = 0.0f;
                    firedodoEvalRegionWaterGerstner(
                        worldXY - windDir * 0.70f,
                        activeWaveT - 0.72f,
                        w1Dir,
                        w2Dir,
                        uWeatherWindAndFrontParams.xy,
                        nScaleX,
                        uWeatherWaterAndWaveParams.x,
                        uWaterDenseGridParams.w,
                        camDist,
                        uWaterWaveSpectralParams,
                        uWaterWaveMotionParams,
                        dispLagUnused,
                        slopeLagUnused,
                        crestLagUnused,
                        foldLag);
                }
            }

            // Section 9E: Calm wave amplitude smoothly right beside camera lens to avoid harsh near-plane clip flicker.
            const float horizDist = length(o.worldCamRel.xy);
            const float nearLensFade = (abs(o.worldCamRel.z) < 2.0f) ? smoothstep(0.65f, 2.80f, horizDist) : 1.0f;

            // Section 9C Step 3: Damp wave amplitude smoothly in shallow water using 256x256 terrain height SRV (8255u).
            float shallowFade = 1.0f;
#ifdef FIREDODO_SM66_BINDLESS
            if (uWaterTerrainHeightParams.z > 1e-6f)
            {
                const float2 tUv = (worldXY - uWaterTerrainHeightParams.xy) * uWaterTerrainHeightParams.z;
                if (tUv.x >= 0.002f && tUv.x <= 0.998f && tUv.y >= 0.002f && tUv.y <= 0.998f)
                {
                    Texture2D<float> terrainH = ResourceDescriptorHeap[uSrvHeapFrameBase + 8255u];
                    SamplerState clampSamp = SamplerDescriptorHeap[firedodoSamplerBankBase() + 8u];
                    const float landZ = terrainH.SampleLevel(clampSamp, tUv, 0.0f);
                    const float waterWorldZ = o.worldCamRel.z + uCameraOriginAndTime.z;
                    const float waterDepthM = max(0.0f, waterWorldZ - landZ);
                    shallowFade = smoothstep(0.10f, 2.40f, waterDepthM);
                }
            }
#endif

            const float dispMask = chebFade * nearLensFade * shallowFade;
            o.color = float4(foldNow * shallowFade, foldLag * shallowFade, chebFade, dispMask);
            if (uWaterDenseGridParams.w > 1e-3f)
            {
                o.worldCamRel.xy += waveDispXYZ.xy * (dispMask * 0.78f);
                o.worldCamRel.z  += waveDispXYZ.z  * dispMask;
                o.positionCS = mul(uMainViewProj, float4(o.worldCamRel, 1.0f));
#ifdef FIREDODO_SM66_BINDLESS
                if ((uPassModeAndFlags & 262144u) != 0u &&
                    dot(uPlanarMirrorPlaneAndActive.xyz, uPlanarMirrorPlaneAndActive.xyz) > 0.25f)
                {
                    o.clipDist = dot(uPlanarMirrorPlaneAndActive.xyz, o.worldCamRel) + uPlanarMirrorPlaneAndActive.w + 0.002f;
                }
#endif
            }
        }
    }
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
#ifdef FIREDODO_HDR_WORLD_RTV
    o.glow = float4(0.0f, 0.0f, 0.0f, saturate(glowMask));
    // I16: Never stamp planar-mirror alpha into main-view unified optical depth buffer (UAV 8223u).
    if (uDxrPhase2Params.y > 0.5f && ((uPassModeAndFlags & 262144u) == 0u) && o.color.a > 0.004f)
    {
        const uint tauQ = min(uint(-log(max(1.0f - saturate(o.color.a), 1e-4f)) * 4096.0f + 0.5f), 40960u);
        if (tauQ > 0u)
        {
            RWTexture2D<uint> uOptDepth = ResourceDescriptorHeap[uSrvHeapFrameBase + 8223u];
            InterlockedAdd(uOptDepth[uint2(input.positionCS.xy)], tauQ);
        }
    }
#else
    o.glow = float4(0.0f, 0.0f, 0.0f, 0.0f);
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
        firedodoApplyBayerDitherClip(input.positionCS.xy, pkt.metaPacked.y);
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
        const float3 hashedWorldPos = input.worldCamRel + uCameraOriginAndTime.xyz;
        const float threshold = firedodoHashedAlphaThreshold(hashedWorldPos, (uint)uWaveDVisualParams.w);
        clip(baseAlpha - threshold);
    }
    else
    {
        clip(baseAlpha - alphaCutoff);
    }
    return float4(0.0f, 0.0f, 0.0f, 0.0f);
}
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
    const float depthW = clamp(10.0f / (1e-5f + pow(z / 5.0f, 2.0f) + pow(z / 200.0f, 6.0f)), 1e-2f, 3e3f);
    const float w = clamp(alpha * depthW, 1e-2f, 3e3f);
    const float3 safeRgb = clamp(max(lit.rgb, float3(0.0f, 0.0f, 0.0f)), float3(0.0f, 0.0f, 0.0f), float3(65000.0f, 65000.0f, 65000.0f));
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
