// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_shaders_lit_bindless.cpp
 * @brief Specialized and bindless native D3D12 3D lit HLSL sources (split from firedodo_d3d12_shaders.cpp in M6a)
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_cutover_internal.h"

#include <cstdint>
#include <string>

static const std::string& getSpecializedLitMeshTemplateBodyLocal()
{
    static const std::string* const sLitMeshTemplateBody = new std::string(
        std::string(R"(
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
        // (>= 0.97f, no mip relaxation) so semi-transparent sheer clothing folds (e.g. organza/silk tops)
        // never write depth and occlude overlapping folds behind them.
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

float4 firedodoSampleAlbedoGrad(float2 uv, float2 ddxUv, float2 ddyUv)
{
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    Texture2D<float4> tex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(pkt.srvHeapIndices.x, 32767u))];
    SamplerState samp = SamplerDescriptorHeap[NonUniformResourceIndex(firedodoSamplerBankBase() + (pkt.metaPacked.x & 7u))];
    return tex.SampleGrad(samp, uv, ddxUv, ddyUv);
}

float4 firedodoSampleNormalWrap(float2 uv, float2 ddxUv, float2 ddyUv)
{
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
    Texture2D<float4> tex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(pkt.srvHeapIndices.y, 32767u))];
    SamplerState samp = SamplerDescriptorHeap[NonUniformResourceIndex(firedodoSamplerBankBase() + (pkt.metaPacked.x & 7u))];
    return tex.SampleGrad(samp, uv, ddxUv, ddyUv);
}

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
#if (FIREDODO_SPEC_KIND != 1)
Texture2D tOrmMap : register(t3);
Texture2D tEmissiveMap : register(t4);
#endif
#if defined(FIREDODO_PBR_EMISSIVE_RGB) && (FIREDODO_SPEC_KIND == 0 || FIREDODO_SPEC_KIND == 3)
cbuffer PbrEmissiveConstants : register(b2)
{
    float4 uPbrEmissiveRgb;
};
#endif
TextureCube<float4> tReflectionProbeCube : register(t5);
#ifdef FIREDODO_PBR_CAPTURED_IBL
TextureCube<float4> tIrradianceProbeCube : register(t8);
#endif
#if defined(FIREDODO_PBR_CAPTURED_IBL) && (FIREDODO_SPEC_KIND == 0 || FIREDODO_SPEC_KIND == 1 || FIREDODO_SPEC_KIND == 3)
Texture2D<float2> tBrdfLut : register(t6);
#endif
SamplerState sLinearWrap : register(s0);
SamplerState sLinearClamp : register(s1);

#if defined(FIREDODO_PBR_ROLE_UV)
struct RoleUvTransform { float3 rowU; float3 rowV; };
StructuredBuffer<RoleUvTransform> tRoleUvTransforms : register(t7);
float2 applyRoleUv(RoleUvTransform transform, float2 uv)
{
    const float3 input = float3(uv, 1.0f);
    return float2(dot(transform.rowU, input), dot(transform.rowV, input));
}
#endif

float4 firedodoSampleAlbedoGrad(float2 uv, float2 ddxUv, float2 ddyUv) { return tAlbedoMap.SampleGrad(sLinearWrap, uv, ddxUv, ddyUv); }
float2 firedodoGetAlbedoDimensions()
{
    uint w = 0u, h = 0u;
    tAlbedoMap.GetDimensions(w, h);
    return float2((w > 0u) ? float(w) : 512.0f, (h > 0u) ? float(h) : 512.0f);
}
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
float  firedodoLoadShadowTexel(int2 xy, int cascadeIdx) { return tShadowMap.Load(int4(xy.x, xy.y, cascadeIdx, 0)); }
#if (FIREDODO_SPEC_KIND != 1)
float4 firedodoSampleOrmWrap(float2 uv, float2 ddxUv, float2 ddyUv) { return tOrmMap.SampleGrad(sLinearWrap, uv, ddxUv, ddyUv); }
float4 firedodoSampleEmissiveWrap(float2 uv, float2 ddxUv, float2 ddyUv) { return tEmissiveMap.SampleGrad(sLinearWrap, uv, ddxUv, ddyUv); }
#else
float4 firedodoSampleEmissiveWrap(float2 uv, float2 ddxUv, float2 ddyUv) { return float4(0.0f, 0.0f, 0.0f, 0.0f); }
#endif
float4 firedodoSampleReflProbeCubeLevel(float3 dir, float lod) { return tReflectionProbeCube.SampleLevel(sLinearClamp, dir, lod); }
#ifdef FIREDODO_PBR_CAPTURED_IBL
float4 firedodoSampleIrrProbeCubeLevel(float3 dir, float lod) { return tIrradianceProbeCube.SampleLevel(sLinearClamp, dir, lod); }
#endif
#if defined(FIREDODO_PBR_CAPTURED_IBL) && (FIREDODO_SPEC_KIND == 0 || FIREDODO_SPEC_KIND == 1 || FIREDODO_SPEC_KIND == 3)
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
        const float2 center = float2(0.22f + 0.56f * h1, 0.22f + 0.56f * h2);
        const float2 d = f - center;
        const float r = length(d);
        const float ringR = age * 0.46f;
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
    // Subtle organic world-space rain-splash / snow-drift edge breakup (~+/-10cm)
    // eliminates straight 12.5cm texel staircases along diagonal roof overhangs.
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
    // Hardware 2x2 bilinear comparison PCF (SamplerComparisonState slot 6, LESS_EQUAL):
    // compares each of the 4 texels individually BEFORE bilinearly blending 0/1 results,
    // completely eliminating scalloped circular iso-contours from depth-thresholding!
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
            // Natural rain-slicked sheen on own + other avatars outdoors (respects Roof Shelter Map).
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
            // Natural snow dusting on upward-facing avatar shoulders, hair, hats & upper clothes;
            // keeps vertical faces clearly recognizable and stays dry indoors via Roof Shelter Map.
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

#ifdef FIREDODO_NATIVE_MAIN_REVERSE_Z
static const bool kMainReverseZ = true;
#else
static const bool kMainReverseZ = false;
#endif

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

bool usesAuthoredPbrMask(uint matFlags)
{
#if (FIREDODO_SPEC_KIND == 0 || FIREDODO_SPEC_KIND == 3)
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
#else
    return false;
#endif
}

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
    const bool isPbrAlphaBlend = (matFlags & (32u | 16u)) == (32u | 16u);
    if (isPbrAlphaBlend && (matFlags & 128u) == 0u && o.positionCS.w > 0.25f)
    {
        float wClamped = clamp(o.positionCS.w, 0.5f, 80.0f);
        const float pbrDecalBias = 0.00006f / wClamped + 0.0000003f * wClamped;
        o.positionCS.z = kMainReverseZ ? min(o.positionCS.w, o.positionCS.z + pbrDecalBias)
                                      : max(0.0f, o.positionCS.z - pbrDecalBias);
    }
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
)") + std::string(R"(
bool isCameraInWaterExclusion()
{
    return (uPlanarMirrorParams.w > 0.5f) || ((uPunctualAndWaveBCounts.w & 8u) != 0u);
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
    // When DXR reflections are active, never render a second Planar Hero Mirror reflection onto opaque
    // mirror surfaces underneath DXR composite (eliminates offset double-image mirror ghosting).
    if (!mirrorActive || isTerrainMat || (((uPunctualAndWaveBCounts.w & 1073741824u) != 0u) && ((matFlags & 16u) == 0u)))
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
#if (FIREDODO_SPEC_KIND == 0 || FIREDODO_SPEC_KIND == 1)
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
#if (FIREDODO_SPEC_KIND == 1)
    bool isGltfPbr = ((matFlags & 32u) != 0u);
    const bool isTerrainMat = true;
#elif (FIREDODO_SPEC_KIND == 2)
    const bool isGltfPbr = false;
    const bool isTerrainMat = false;
#elif (FIREDODO_SPEC_KIND == 3)
    const bool isGltfPbr = true;
    const bool isTerrainMat = false;
#else
    bool isGltfPbr = ((matFlags & 32u) != 0u);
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
#if (FIREDODO_SPEC_KIND == 3)
    albedo = max(firedodoSrgbToLinearRgb(rawFilteredBaseRgb) * input.color.rgb * max(uBaseColorFactor.rgb, 0.0f), 0.0f);
#elif (FIREDODO_SPEC_KIND == 2)
    if (useLinearMeshAlbedo)
    {
        float3 srgbDiffuse = max(rawFilteredBaseRgb * max(input.color.rgb, 0.0f) * max(uBaseColorFactor.rgb, 0.0f), 0.0f);
        albedo = firedodoSrgbToLinearRgb(srgbDiffuse);
    }
#else
    if (isGltfPbr)
    {
        albedo = max(firedodoSrgbToLinearRgb(rawFilteredBaseRgb) * input.color.rgb * max(uBaseColorFactor.rgb, 0.0f), 0.0f);
    }
    else if (useLinearMeshAlbedo)
    {
        float3 srgbDiffuse = max(rawFilteredBaseRgb * max(input.color.rgb, 0.0f) * max(uBaseColorFactor.rgb, 0.0f), 0.0f);
        albedo = firedodoSrgbToLinearRgb(srgbDiffuse);
    }
#endif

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
)") + std::string(R"(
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
#if (FIREDODO_SPEC_KIND == 1)
    const bool isRiggedTwoSidedCard = false;
#else
    // Only alpha-blend / 2-pass hair / hashed-alpha rigged cards use two-sided card lighting & CSM fallback.
    // Solid BoM alpha-masked rigged bodies (e.g. eBODY Reborn with alpha cuts under addons) must shade
    // identically to opaque addons and receive full-resolution DXR ray-traced shadows, GTAO, and skin SSS.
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

#if (FIREDODO_SPEC_KIND == 2)
    const bool isPbrMat = false;
#elif (FIREDODO_SPEC_KIND == 3)
    const bool isPbrMat = true;
#elif (FIREDODO_SPEC_KIND == 1)
    bool isPbrMat = isGltfPbr;
#else
    bool isPbrMat = isGltfPbr || ((matFlags & 2u) != 0u);
#endif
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
)") + std::string(R"(
    bool hasTerrainSplat4 = false;
#if defined(FIREDODO_SM66_BINDLESS) && (FIREDODO_SPEC_KIND == 0 || FIREDODO_SPEC_KIND == 1)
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

#if defined(FIREDODO_SM66_BINDLESS) || (defined(FIREDODO_PBR_EMISSIVE_RGB) && (FIREDODO_SPEC_KIND == 0 || FIREDODO_SPEC_KIND == 3))
    const float3 legacySpecColor = (!isGltfPbr && uPbrEmissiveRgb.w < -0.5f)
        ? saturate(uPbrEmissiveRgb.rgb)
        : float3(1.0f, 1.0f, 1.0f);
#else
    const float3 legacySpecColor = float3(1.0f, 1.0f, 1.0f);
#endif
#if (FIREDODO_SPEC_KIND == 1)
    if (!hasTerrainSplat4)
    {
        specTint = legacySpecColor;
        metallic = 0.0f;
    }
#elif (FIREDODO_SPEC_KIND == 2)
    if ((matFlags & 8u) != 0u)
    {
        float4 specSample = firedodoSampleOrmWrap(detailUv, dDetailUvDx, dDetailUvDy);
        // Paket 3: OpenGL materialF.glsl:272,360: spec.rgb *= specular_color.rgb; env = env_intensity * spec.a (never glossiness!).
        specTint = specSample.rgb * legacySpecColor;
        legacyEnvIntensity = saturate(legacyEnvIntensity * specSample.a);
        metallic = 0.0f;
    }
    else
    {
        specTint = legacySpecColor;
        metallic = 0.0f;
    }
#elif (FIREDODO_SPEC_KIND == 3)
    if ((matFlags & 2u) != 0u)
    {
        float4 ormSample = firedodoSampleOrmWrap(ormUv, dOrmUvDx, dOrmUvDy);
        aoFactor = saturate(ormSample.r);
        roughness = saturate(roughness * ormSample.g);
        const float ormMetal = saturate(ormSample.b);
        const bool isDaeOrmAlphaMir = isExplicitMirrorFrag && (outAlpha <= 0.26f) && (uMaterialParams.y < 0.05f) && (ormMetal >= 0.50f);
        metallic = isDaeOrmAlphaMir ? ormMetal : saturate(metallic * ormMetal);
    }
    else if ((matFlags & 4096u) != 0u)
    {
        metallic = 0.0f;
        roughness = clamp(roughness, 0.08f, 0.85f);
    }
#else
    float detailUvFootprint = max(length(dDetailUvDx), length(dDetailUvDy));
    float distDetailFade = 1.0f - saturate((camDist - 12.0f) * 0.025f);
    float footprintDetailFade = 1.0f - saturate((detailUvFootprint - 0.012f) * 28.0f);
    float combinedDetailWeight = distDetailFade * footprintDetailFade;

    if (!hasTerrainSplat4)
    {
        if ((matFlags & 2u) != 0u)
        {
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
            metallic = 0.0f;
            roughness = clamp(roughness, 0.08f, 0.85f);
        }
        else if ((matFlags & 8u) != 0u)
        {
            float4 specSample = firedodoSampleOrmWrap(detailUv, dDetailUvDx, dDetailUvDy);
            // Paket 3: OpenGL materialF.glsl:272,360: spec.rgb *= specular_color.rgb; env = env_intensity * spec.a (never glossiness!).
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
#endif
)") + std::string(R"(
    const float matAoFactor = aoFactor;
    // Coplanar alpha-blend avatar overlays (HD eyeshadow, HD lipgloss, eyeliner, blush, tattoos,
    // corneas) hug opaque face/body skin within ~4 mm and inherit its exact XeGTAO and DXR+CSM
    // shadow visibility; billowing sheer cloth & floating hair (> 10 mm from body) stay excluded.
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
            const bool hasUsableFrame = (hasAuthoredTextureAnimation || isGltfMesh || isRiggedTwoSidedCard)
                ? (maxTB > 1e-34f && isfinite(maxTB))
                : (maxTB > 1e-10f);
            if (hasUsableFrame)
            {
                float invMax = rsqrt(maxTB);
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
#if (FIREDODO_SPEC_KIND == 1)
    if (emissiveBoost > 0.0f && (!hasLiveA4Sky || emissiveBoost <= 0.5f))
    {
        emissiveTexRgb = albedo * emissiveBoost;
    }
#elif (FIREDODO_SPEC_KIND == 2)
    if (emissiveBoost > 0.0f)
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
        legacyEmissiveMask = max(legacyEmissiveMask, saturate(texAlpha) * min(-uMaterialParams.z, 1.0f));
    }
#elif (FIREDODO_SPEC_KIND == 3)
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
            if ((matFlags & 4u) != 0u)
            {
                float3 emSample = firedodoSampleEmissiveWrap(emissiveUv, dEmissiveUvDx, dEmissiveUvDy).rgb;
                emissiveTexRgb = firedodoSrgbToLinearRgb(emSample) * max(uPbrEmissiveRgb.rgb, 0.0f);
            }
        }
        else if (uPbrEmissiveRgb.w > 0.5f)
        {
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
)") + std::string(R"(
#else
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
                if ((matFlags & 4u) != 0u)
                {
                    float3 emSample = firedodoSampleEmissiveWrap(emissiveUv, dEmissiveUvDx, dEmissiveUvDy).rgb;
                    emissiveTexRgb = firedodoSrgbToLinearRgb(emSample) * max(uPbrEmissiveRgb.rgb, 0.0f);
                }
            }
            else if (uPbrEmissiveRgb.w > 0.5f)
            {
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
        // Paket 3: DIFFUSE_ALPHA_MODE_EMISSIVE blends lit -> albedo via mix() (softenLightF.glsl:987);
        // only extra Prim Glow above self-lit baseline is additive.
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
#endif
    const float emPeak = max(emissiveTexRgb.r, max(emissiveTexRgb.g, emissiveTexRgb.b));
    hdrGlowMask = max(hdrGlowMask, saturate((emPeak - 1.0f) * 0.35f));
)") + std::string(R"(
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
#if (FIREDODO_SPEC_KIND == 1 || FIREDODO_SPEC_KIND == 3)
    const bool isTwoSidedBlinnFoliage = false;
#else
    const bool isTwoSidedBlinnFoliage = !isGltfPbr && (resolvedAlphaCutoff > 0.001f) && ((matFlags & 128u) == 0u);
#endif
#if (FIREDODO_SPEC_KIND == 1 || FIREDODO_SPEC_KIND == 2)
    const bool isPbrCutoutFoliage = false;
#else
    const bool isPbrCutoutFoliage = isGltfPbr && !isTerrainMat && ((matFlags & 128u) == 0u) && (resolvedAlphaCutoff >= 0.02f || usesAuthoredPbrMask(matFlags));
#endif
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
            sunlit *= 1.35f;
        }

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
            // Paket 3: Preserve subtle sky color temperature in probe0 sky irradiance so skin tones stay natural.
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
)") + std::string(R"(
        float gtaoBentConf = 0.0f;
        // Paket 3: Disable GTAO bent-normal downward tilt on legacy & rigged avatar surfaces so eye sockets/sclera stay bright.
        const bool skipGtaoBentNormal = isRiggedTwoSidedCard || (!isGltfPbr && !isTerrainMat) || ((matFlags & 128u) != 0u);
        const float3 gtaoBentN = skipGtaoBentNormal
            ? N
            : firedodoSampleScreenGtaoBentNormal(input.positionCS.xy, N, gtaoBentConf);
        const float probeRadRoughness = (!isGltfPbr && legacyGloss <= 1e-4f && legacyEnvIntensity > 1e-4f) ? 0.0f : roughness;
        float capturedRadWeight = 0.0f;
#if defined(FIREDODO_PBR_CAPTURED_IBL) || defined(FIREDODO_SM66_BINDLESS)
#ifdef FIREDODO_SM66_BINDLESS
        const bool capturedIblActive = isBindlessCapturedIblActive();
#else
        const bool capturedIblActive = true;
#endif
#ifdef FIREDODO_SM66_BINDLESS
        const bool isPlanarMirrorIblSkip = ((uPassModeAndFlags & 262144u) != 0u);
        const uint activeMultiProbeCount = min(uPunctualAndWaveBCounts.z, 16u);
        float mpRadW = 0.0f;
        if (activeMultiProbeCount > 0u && !isPlanarMirrorIblSkip)
        {
            float3 irrDirN = gtaoBentN;
            mpRadW = firedodoEvaluateBindlessMultiProbes(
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
#else
        const bool isPlanarMirrorIblSkip = false;
        const float mpRadW = 0.0f;
#endif
        {
            const float capturedProbeRadius = uReflectionProbePosRadius.w;
            if (!isPlanarMirrorIblSkip && mpRadW < 0.99f &&
                capturedIblActive && capturedProbeRadius > 0.0f && isfinite(capturedProbeRadius) &&
                (uReflectionProbeParams.z > 0.5f || (!a4ClassicMode && uReflectionProbeParams.y > 0.5f)))
            {
                float3 probeOffset = (input.worldCamRel - uReflectionProbePosRadius.xyz) / capturedProbeRadius;
                float probeOffsetSq = dot(probeOffset, probeOffset);
                if (probeOffsetSq < 1.0f)
                {
                    float probeWeight = (1.0f - smoothstep(0.64f, 1.0f, probeOffsetSq)) * (1.0f - mpRadW);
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
                        float3 irrN = gtaoBentN;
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
        float mirrorBlend = 0.0f;
#if (FIREDODO_SPEC_KIND != 1) && defined(FIREDODO_SM66_BINDLESS)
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
#if (FIREDODO_SPEC_KIND == 3)
        {
            float nv = clamp(abs(dot(N, V)), 0.001f, 1.0f);
            float so = saturate(pow(nv + matAoFactor, 2.0f) - 1.0f + matAoFactor);
            iblRadiance *= lerp(so, 1.0f, clamp((1.0f - roughness) * 0.75f, 0.0f, 0.85f));
            float gtaoSpecOcc = computeSpecularAO(nv, gtaoAo, roughness, uPunctualAndWaveBCounts.w);
            if (gtaoBentConf > 0.01f)
            {
                const float bentSpecVis = smoothstep(-0.18f, 0.32f, dot(R_ibl, gtaoBentN));
                gtaoSpecOcc *= lerp(1.0f, bentSpecVis, gtaoBentConf * (1.0f - roughness * 0.55f));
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

            float3 pbrColor = irradiance * dc * aoFactor;
            if (a4ClassicMode)
            {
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
#elif (FIREDODO_SPEC_KIND == 2)
        {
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
            float bpPatinaVis = 0.0f;
#if defined(FIREDODO_PBR_CAPTURED_IBL) || defined(FIREDODO_SM66_BINDLESS)
#if !defined(FIREDODO_SPEC_KIND) || (FIREDODO_SPEC_KIND != 1)
#ifdef FIREDODO_SM66_BINDLESS
            const float explicitBpMirror = (isExplicitMirrorFrag && (legacyGloss > 0.45f || legacyEnvIntensity >= 0.70f))
                ? max(smoothstep(0.45f, 0.78f, legacyGloss), smoothstep(0.60f, 0.75f, legacyEnvIntensity))
                : 0.0f;
            const float bpMirrorFactor = saturate(max(mirrorBlend, explicitBpMirror));
            const float glossyMirrorBoost = bpMirrorFactor * max(smoothstep(0.45f, 0.75f, legacyGloss), smoothstep(0.60f, 0.75f, legacyEnvIntensity));
            bpMirrorBoost = max(glossyMirrorBoost, mirrorBlend * legacyPlanarEnvWeight);
            const float bpMaxAlb = max(albedo.r, max(albedo.g, albedo.b));
            bpPatinaVis = (!isTerrainMat && outAlpha < 0.98f)
                ? saturate(max((outAlpha - 0.30f) * 1.65f, (bpMaxAlb - 0.12f) * 2.2f))
                : 0.0f;
            bpMirrorBoost *= (1.0f - 0.75f * bpPatinaVis);
            if (bpMirrorBoost > 0.0f)
            {
                envMask = lerp(envMask, max(envMask, 0.92f), bpMirrorBoost);
                bpEnvGain = lerp(bpEnvGain, 0.95f, bpMirrorBoost);
                bpSpecTint = lerp(bpSpecTint, max(bpSpecTint, float3(0.90f, 0.90f, 0.92f)), bpMirrorBoost);
            }
#endif
#endif
#endif
            float3 kD_bp = (1.0f - 0.96f * bpMirrorBoost).xxx;
            if (!isTerrainMat && bpMirrorBoost > 0.05f && outAlpha < 0.98f && legacyEnvIntensity >= 0.25f)
            {
                kD_bp *= lerp(outAlpha, 1.0f, bpPatinaVis);
                float targetBpMirAlpha = bpMirrorBoost * 0.75f;
#if !defined(FIREDODO_SPEC_KIND) || (FIREDODO_SPEC_KIND != 1)
#ifdef FIREDODO_SM66_BINDLESS
                targetBpMirAlpha = lerp(targetBpMirAlpha, 0.985f, saturate(mirrorBlend * max(smoothstep(0.45f, 0.78f, legacyGloss), smoothstep(0.60f, 0.75f, legacyEnvIntensity))));
#endif
#endif
                outAlpha = max(outAlpha, saturate(targetBpMirAlpha));
            }
)") + std::string(R"(
            const float bpEffGtao = lerp(gtaoAo, 1.0f, bpMirrorBoost);
            const float bpEffAoFactor = lerp(aoFactor, matAoFactor, bpMirrorBoost);
            float3 bpDiffuse;
            if (a4ClassicMode)
            {
                // I8: Keep original sRGB-domain ambient+sun sum and derive splitDiffAmb by subtraction.
                float daCls = pow(NdotL, 1.2f);
                float3 sunContribCls = min(daCls, shadowVis).xxx;
                const float3 bpSunTerm = firedodoLinearToSrgbRgb(sunContribCls) * sunlit * 0.7f;
                const float3 bpScale = albedo * kD_bp * matAoFactor;
                bpDiffuse = firedodoSrgbToLinearRgb(
                    irradiance * (0.9f * bpEffGtao) + bpSunTerm) * bpScale;
                const float3 bpSunOnlyLin = firedodoSrgbToLinearRgb(bpSunTerm) * bpScale;
                splitDiffAmb = max(bpDiffuse - bpSunOnlyLin, 0.0f);
            }
            else
            {
                splitDiffAmb = max(albedo * kD_bp * irradiance * bpEffAoFactor, 0.0f);
                bpDiffuse = albedo * kD_bp * (irradiance * bpEffAoFactor + sunlit * (NdotL * shadowVis));
            }
            float3 sunSpecCol = a4ClassicMode ? firedodoSrgbToLinearRgb(max(sunlit, 0.0f)) : sunlit;
            float3 bpSpecN = specAaFilteredN;
            float3 bpSpec = firedodoEvalLegacyBlinnSpec(bpSpecN, V, L, legacyGloss, shadowVis, sunSpecCol, bpSpecTint);
            float envShadowAtten = lerp(lerp(0.35f, 1.0f, shadowVis), 1.0f, max(bpMirrorBoost, capturedRadWeight * shinyMirrorHint));
            const float bpSpecAo = matAoFactor * computeSpecularAO(NdotV, bpEffGtao, roughness, uPunctualAndWaveBCounts.w);
            lit = bpDiffuse;
            const bool allowBpGlare = ((matFlags & 16u) != 0u) && (((matFlags & 256u) == 0u) || ((matFlags & 512u) != 0u));
            firedodoApplyLegacyGlossAndEnv(
                lit, albedo, bpSpec, iblRadiance, legacyEnvRad, bpSpecTint, legacyGloss, envMask,
                legacyEmissiveMask, NdotV, bpSpecAo, bpMirrorBoost, bpEnvGain, envShadowAtten,
                emissiveTexRgb, allowBpGlare, input.color.a, outAlpha);
            splitSpecIbl = max(lit - bpDiffuse - bpSpec - emissiveTexRgb, 0.0f);
            if (emissiveBoost > 0.5f && (matFlags & 1024u) == 0u && (matFlags & 4u) == 0u && (matFlags & 0x00100000u) == 0u)
            {
                lit = max(lit, albedo * (a4ClassicMode ? 1.0f : 1.25f));
                splitDiffAmb = float3(0.0f, 0.0f, 0.0f);
                splitSpecIbl = float3(0.0f, 0.0f, 0.0f);
            }
        }
)") + std::string(R"(
#else
        if (isGltfPbr)
        {
            float nv = clamp(abs(dot(N, V)), 0.001f, 1.0f);
            float so = saturate(pow(nv + matAoFactor, 2.0f) - 1.0f + matAoFactor);
            iblRadiance *= lerp(so, 1.0f, clamp((1.0f - roughness) * 0.75f, 0.0f, 0.85f));
            float gtaoSpecOcc = computeSpecularAO(nv, gtaoAo, roughness, uPunctualAndWaveBCounts.w);
            if (gtaoBentConf > 0.01f)
            {
                const float bentSpecVis = smoothstep(-0.18f, 0.32f, dot(R_ibl, gtaoBentN));
                gtaoSpecOcc *= lerp(1.0f, bentSpecVis, gtaoBentConf * (1.0f - roughness * 0.55f));
            }

            float dielectricF0 = isSmoothHorizontalPond ? 0.18f : 0.04f;
            float3 dc = albedo * (1.0f - dielectricF0) * (1.0f - metallic);
            float3 sc = lerp(float3(dielectricF0, dielectricF0, dielectricF0), albedo, metallic);
            bool notMirrorSurface = true;
#if (FIREDODO_SPEC_KIND != 1) && defined(FIREDODO_SM66_BINDLESS)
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

            float3 pbrColor = irradiance * dc * aoFactor;
            if (a4ClassicMode)
            {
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
        else
        {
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
            float bpPatinaVis = 0.0f;
#if defined(FIREDODO_PBR_CAPTURED_IBL) || defined(FIREDODO_SM66_BINDLESS)
#if !defined(FIREDODO_SPEC_KIND) || (FIREDODO_SPEC_KIND != 1)
#ifdef FIREDODO_SM66_BINDLESS
            const float explicitBpMirror = (isExplicitMirrorFrag && (legacyGloss > 0.45f || legacyEnvIntensity >= 0.70f))
                ? max(smoothstep(0.45f, 0.78f, legacyGloss), smoothstep(0.60f, 0.75f, legacyEnvIntensity))
                : 0.0f;
            const float bpMirrorFactor = saturate(max(mirrorBlend, explicitBpMirror));
            const float glossyMirrorBoost = bpMirrorFactor * max(smoothstep(0.45f, 0.75f, legacyGloss), smoothstep(0.60f, 0.75f, legacyEnvIntensity));
            bpMirrorBoost = max(glossyMirrorBoost, mirrorBlend * legacyPlanarEnvWeight);
            const float bpMaxAlb = max(albedo.r, max(albedo.g, albedo.b));
            bpPatinaVis = (!isTerrainMat && outAlpha < 0.98f)
                ? saturate(max((outAlpha - 0.30f) * 1.65f, (bpMaxAlb - 0.12f) * 2.2f))
                : 0.0f;
            bpMirrorBoost *= (1.0f - 0.75f * bpPatinaVis);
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
            if (!isTerrainMat && bpMirrorBoost > 0.05f && outAlpha < 0.98f && legacyEnvIntensity >= 0.25f)
            {
                kD_bp *= lerp(outAlpha, 1.0f, bpPatinaVis);
                float targetBpMirAlpha = bpMirrorBoost * 0.75f;
#if !defined(FIREDODO_SPEC_KIND) || (FIREDODO_SPEC_KIND != 1)
#ifdef FIREDODO_SM66_BINDLESS
                targetBpMirAlpha = lerp(targetBpMirAlpha, 0.985f, saturate(mirrorBlend * max(smoothstep(0.45f, 0.78f, legacyGloss), smoothstep(0.60f, 0.75f, legacyEnvIntensity))));
#endif
#endif
                outAlpha = max(outAlpha, saturate(targetBpMirAlpha));
            }
)") + std::string(R"(
            const float bpEffGtao = lerp(gtaoAo, 1.0f, bpMirrorBoost);
            const float bpEffAoFactor = lerp(aoFactor, matAoFactor, bpMirrorBoost);
            float3 bpDiffuse;
            if (a4ClassicMode)
            {
                // I8: Keep original sRGB-domain ambient+sun sum and derive splitDiffAmb by subtraction.
                float daCls = pow(NdotL, 1.2f);
                float3 sunContribCls = min(daCls, shadowVis).xxx;
                const float3 bpSunTerm = firedodoLinearToSrgbRgb(sunContribCls) * sunlit * 0.7f;
                const float3 bpScale = albedo * kD_bp * matAoFactor;
                bpDiffuse = firedodoSrgbToLinearRgb(
                    irradiance * (0.9f * bpEffGtao) + bpSunTerm) * bpScale;
                const float3 bpSunOnlyLin = firedodoSrgbToLinearRgb(bpSunTerm) * bpScale;
                splitDiffAmb = max(bpDiffuse - bpSunOnlyLin, 0.0f);
            }
            else
            {
                splitDiffAmb = max(albedo * kD_bp * irradiance * bpEffAoFactor, 0.0f);
                bpDiffuse = albedo * kD_bp * (irradiance * bpEffAoFactor + sunlit * (NdotL * shadowVis));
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
                if (gtaoBentConf > 0.01f)
                {
                    const float bentSpecVisT = smoothstep(-0.18f, 0.32f, dot(R_ibl, gtaoBentN));
                    gtaoSpecOccT *= lerp(1.0f, bentSpecVisT, gtaoBentConf * (1.0f - roughness * 0.55f));
                }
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
                    lit, albedo, bpSpec, iblRadiance, legacyEnvRad, bpSpecTint, legacyGloss, envMask,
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
#endif
    }
    else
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
#ifdef FIREDODO_SM66_BINDLESS
        const bool skipAnalyticProbeLoop =
            ((uPassModeAndFlags & 262144u) != 0u) || (uPunctualAndWaveBCounts.z > 0u);
#else
        const bool skipAnalyticProbeLoop = false;
#endif
        if (!skipAnalyticProbeLoop &&
            probeCount > 0u &&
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
        if (needEnvReflection && !isTerrainMat && ((uPassModeAndFlags & 262144u) == 0u))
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
#ifdef FIREDODO_SM66_BINDLESS
    else if (!isParticle && ((uPunctualAndWaveBCounts.w & 2097152u) != 0u) && ((uPassModeAndFlags & 262144u) == 0u))
#else
    else if (!isParticle && ((uPunctualAndWaveBCounts.w & 2097152u) != 0u))
#endif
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
    // Wildfire R154 (PT Steg 2) + I7: When ReSTIR DI handles opaque local lights with hardware DXR shadows,
    // skip unshadowed raster direct punctual lights on dry opaque/masked primary surfaces, while keeping
    // skin SSS / two-sided foliage backface and submerged pool bottoms viewed from above water.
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
    if (useLinearMeshAlbedo)
    {
        return float4(firedodoSanitizeHdrRgb(lit), finalHdrAlpha);
    }
    return float4(firedodoSrgbToLinearRgb(saturate(lit)), finalHdrAlpha);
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
#if (FIREDODO_SPEC_KIND == 1) || defined(FIREDODO_LIT_ZERO_WRITE) || defined(FIREDODO_PLANAR_MIRROR_OPAQUE)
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
#if (FIREDODO_SPEC_KIND != 1) && !defined(FIREDODO_PLANAR_MIRROR_OPAQUE)
#ifndef FIREDODO_LIT_ZERO_WRITE
    if ((uPassModeAndFlags & 0xFFu) != 2u)
    {
        firedodoApplyPassPlanarMirrorClip(input.worldCamRel);
    }
#endif
    if (debugMeta0 == 0u)
    {
        firedodoApplyBayerDitherClip(input.positionCS.xy, pkt.metaPacked.y);
    }
#endif
    uint matFlags = 0u;
    float unusedCutoff = 0.0f;
    bindlessResolveFlagsAndCutoff(pkt, matFlags, unusedCutoff);
    const float2 uvScale = pkt.texCoordScaleBias.xy;
#else
    uint matFlags = (uint)(uTexCoordScaleBias.w + 0.5f);
    const float2 uvScale = uTexCoordScaleBias.xy;
#endif
#if (FIREDODO_SPEC_KIND == 1)
    float2 baseUv = input.uv * uvScale;
#elif (FIREDODO_SPEC_KIND == 2 || FIREDODO_SPEC_KIND == 3)
    float2 baseUv = input.uv;
#else
    float2 baseUv = ((matFlags & 2048u) != 0u) ? (input.uv * uvScale) : input.uv;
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
#if (FIREDODO_SPEC_KIND == 1)
    bool skipSingleTerr = false;
#ifdef FIREDODO_SM66_BINDLESS
    if (uPunctualAndWaveBCounts.y > 0u)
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
        float camDistSq = dot(input.worldCamRel, input.worldCamRel);
        if (camDistSq > 196.0f)
        {
            float detileBlend = saturate((sqrt(camDistSq) - 14.0f) * 0.022f) * 0.38f;
            float3 macroRgb = firedodoSampleAlbedoGrad(baseUv * 0.37f + float2(0.17f, 0.43f), dBaseUvDx * 0.37f, dBaseUvDy * 0.37f).rgb;
            texColor.rgb = lerp(texColor.rgb, macroRgb, detileBlend);
        }
    }
#elif (FIREDODO_SPEC_KIND == 2 || FIREDODO_SPEC_KIND == 3)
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

#if (FIREDODO_SPEC_ALPHA_MASK == 0)
#if (FIREDODO_SPEC_KIND == 1) || defined(FIREDODO_LIT_ZERO_WRITE)
[earlydepthstencil]
#endif
float4 PSLitMeshMain(VS3DOut input, bool isFrontFace : SV_IsFrontFace) : SV_Target0
{
    return PSLitOpaqueMain(input, isFrontFace);
}
#else
)") + std::string(R"(
float4 PSLitMeshCommonWithGlow(VS3DOut input, bool isFrontFace, bool emitDualSrcGlow, out float outGlowMask)
{
    outGlowMask = 0.0f;
#ifdef FIREDODO_SM66_BINDLESS
    gFiredodoActiveDrawPacketIndex = input.drawPktIdx;
#endif
    const uint debugMeta0 = firedodoGetDebugAlphaMetaFlags();
#ifdef FIREDODO_SM66_BINDLESS
    const FiredodoGpuDrawPacket pkt = gDrawPackets[gFiredodoActiveDrawPacketIndex];
#if (FIREDODO_SPEC_KIND != 1)
    if (debugMeta0 == 0u)
    {
        firedodoApplyBayerDitherClip(input.positionCS.xy, pkt.metaPacked.y);
    }
#endif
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
    const float2 uvScale = pkt.texCoordScaleBias.xy;
#else
    uint matFlags = (uint)(uTexCoordScaleBias.w + 0.5f);
    float alphaCutoff = uTexCoordScaleBias.z;
    const float2 uvScale = uTexCoordScaleBias.xy;
#endif
#if (FIREDODO_SPEC_KIND == 1)
    float2 baseUv = input.uv * uvScale;
#elif (FIREDODO_SPEC_KIND == 2 || FIREDODO_SPEC_KIND == 3)
    float2 baseUv = input.uv;
#else
    float2 baseUv = ((matFlags & 2048u) != 0u) ? (input.uv * uvScale) : input.uv;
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
#if (FIREDODO_SPEC_KIND == 1)
    bool skipSingleTerr = false;
#ifdef FIREDODO_SM66_BINDLESS
    if (uPunctualAndWaveBCounts.y > 0u)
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
        float camDistSq = dot(input.worldCamRel, input.worldCamRel);
        if (camDistSq > 196.0f)
        {
            float detileBlend = saturate((sqrt(camDistSq) - 14.0f) * 0.022f) * 0.38f;
            float3 macroRgb = firedodoSampleAlbedoGrad(baseUv * 0.37f + float2(0.17f, 0.43f), dBaseUvDx * 0.37f, dBaseUvDy * 0.37f).rgb;
            texColor.rgb = lerp(texColor.rgb, macroRgb, detileBlend);
        }
    }
#elif (FIREDODO_SPEC_KIND == 2 || FIREDODO_SPEC_KIND == 3)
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
#if (defined(FIREDODO_PBR_AUTHORED_MASK) || defined(FIREDODO_SM66_BINDLESS)) && (FIREDODO_SPEC_KIND == 0 || FIREDODO_SPEC_KIND == 3)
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
        // Paket 3: Do not clip nearly-clear glossy/shiny legacy translucent faces (corneas / glass)
        // so catchlights survive glare alpha lift (materialF.glsl:479-481).
        const bool isLegacyGlareAlpha = ((matFlags & (32u | 16u)) == 16u) &&
            (((matFlags & 256u) == 0u) || ((matFlags & 512u) != 0u)) &&
            (alphaCutoff < 0.02f) &&
            (((1.0f - uMaterialParams.x) > 0.05f) || (uMaterialParams.y > 0.05f));
        float effCutoff = isLegacyGlareAlpha
            ? 0.0f
            : ((isPbrAlphaBlend && ((matFlags & (128u | 256u | 512u)) == 0u) && alphaCutoff < 0.02f) ? (1.0f / 1024.0f) : alphaCutoff);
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
#if (defined(FIREDODO_PBR_AUTHORED_MASK) || defined(FIREDODO_SM66_BINDLESS)) && (FIREDODO_SPEC_KIND == 0 || FIREDODO_SPEC_KIND == 3)
            !authoredPbrMask &&
#endif
            alphaCutoff > 0.0f && alphaCutoff < 0.02f)))
    {
        outAlpha = saturate(baseAlpha);
    }
#if defined(FIREDODO_SM66_BINDLESS)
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
    // Paket 4: Pass 5 Hair Core PSO is depth-only (RenderTargetWriteMask = 0); Pass 6 Fringe shades full [0.004..1.0].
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

#if defined(FIREDODO_LIT_ZERO_WRITE)
[earlydepthstencil]
#endif
float4 PSLitMeshMain(VS3DOut input, bool isFrontFace : SV_IsFrontFace) : SV_Target0
{
    float unusedGlow = 0.0f;
    return PSLitMeshCommonWithGlow(input, isFrontFace, false, unusedGlow);
}
#endif

#ifdef FIREDODO_SM66_BINDLESS
VS3DOut VSLitMeshBindlessMain(VS3DIn input) { return VSLitMeshMain(input); }
#if (FIREDODO_SPEC_KIND == 1) || defined(FIREDODO_LIT_ZERO_WRITE)
[earlydepthstencil]
#endif
float4 PSLitOpaqueBindlessMain(VS3DOut input, bool isFrontFace : SV_IsFrontFace) : SV_Target0 { return PSLitOpaqueMain(input, isFrontFace); }
float4 PSLitMain(VS3DOut input, bool isFrontFace : SV_IsFrontFace) : SV_Target0 { return PSLitMeshMain(input, isFrontFace); }
#if defined(FIREDODO_LIT_ZERO_WRITE)
[earlydepthstencil]
#endif
float4 PSLitMeshBindlessMain(VS3DOut input, bool isFrontFace : SV_IsFrontFace) : SV_Target0 { return PSLitMeshMain(input, isFrontFace); }
#if (FIREDODO_SPEC_ALPHA_MASK != 0)
struct PSLitDualSrcOut
{
    float4 color : SV_Target0;
    float4 glow  : SV_Target1;
};
// Wildfire R159c: Dual-source alpha-blend pixel shader writes exact opacity in SV_Target0.a for RGB blending
// AND perceptual prim-glow mask in SV_Target1.a (blended via SrcBlendAlpha=SRC1_ALPHA, DestBlendAlpha=ONE)
// so SL POOL_ALPHA glowing lamps / fairy lights emit real prim-glow bloom while non-glowing glass leaves worldHdr.a untouched.
PSLitDualSrcOut PSLitAlphaDualSrcBindlessMain(VS3DOut input, bool isFrontFace : SV_IsFrontFace)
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
PSLitDualSrcOut PSLitAlphaDualSrcEarlyZBindlessMain(VS3DOut input, bool isFrontFace : SV_IsFrontFace)
{
    return PSLitAlphaDualSrcBindlessMain(input, isFrontFace);
}
#endif
#endif
)"));
    return *sLitMeshTemplateBody;
}

// specializedKind: 0 = FullUber, 1 = TerrainOnly, 2 = LegacyBlinnOnly, 3 = GltfPbrOnly
std::string firedodoBuildSpecializedLitMeshPsHlsl(
    std::uint32_t specializedKind,
    bool alphaMaskDiscard,
    bool pbrEmissiveRgb)
{
    const std::uint32_t clampedKind = (specializedKind <= 3u) ? specializedKind : 0u;
    const bool enableEmissiveRgb = pbrEmissiveRgb && (clampedKind == 0u || clampedKind == 3u);
    const std::string& body = getSpecializedLitMeshTemplateBodyLocal();

    std::string header;
    header.reserve(256u + body.size());
    header += "#define FIREDODO_SPEC_KIND ";
    header += static_cast<char>('0' + clampedKind);
    header += "\n#define FIREDODO_SPEC_ALPHA_MASK ";
    header += alphaMaskDiscard ? "1\n" : "0\n";
    if (enableEmissiveRgb)
    {
        header += "#ifndef FIREDODO_PBR_EMISSIVE_RGB\n#define FIREDODO_PBR_EMISSIVE_RGB 1\n#endif\n";
    }
    else
    {
        header += "#ifdef FIREDODO_PBR_EMISSIVE_RGB\n#undef FIREDODO_PBR_EMISSIVE_RGB\n#endif\n";
    }
    header += body;
    return header;
}

const char* firedodoGetBindlessCutover3DAndSkyHlsl() noexcept
{
    static const std::string* const sBindless3DAndSkyHlsl = []() -> const std::string* {
        std::string s = "#ifndef FIREDODO_SM66_BINDLESS\n#define FIREDODO_SM66_BINDLESS 1\n#endif\n";
        s += firedodo_d3d12_cutover::firedodoGetNativeCutover3DAndSkyHlsl();
        return new std::string(std::move(s));
    }();
    return sBindless3DAndSkyHlsl->c_str();
}

const char* firedodoGetBindlessSpecializedLitMeshPsHlsl(std::uint32_t specKind) noexcept
{
    const std::uint32_t clampedKind = (specKind <= 3u) ? specKind : 0u;
    static const std::string* const sBindlessSpecHlsl[4] = {
        []() -> const std::string* {
            std::string s =
                "#ifndef FIREDODO_SM66_BINDLESS\n#define FIREDODO_SM66_BINDLESS 1\n#endif\n"
                "#define FIREDODO_SPEC_KIND 0\n"
                "#ifndef FIREDODO_SPEC_ALPHA_MASK\n#define FIREDODO_SPEC_ALPHA_MASK 1\n#endif\n";
            s += getSpecializedLitMeshTemplateBodyLocal();
            return new std::string(std::move(s));
        }(),
        []() -> const std::string* {
            std::string s =
                "#ifndef FIREDODO_SM66_BINDLESS\n#define FIREDODO_SM66_BINDLESS 1\n#endif\n"
                "#define FIREDODO_SPEC_KIND 1\n"
                "#ifndef FIREDODO_SPEC_ALPHA_MASK\n#define FIREDODO_SPEC_ALPHA_MASK 1\n#endif\n";
            s += getSpecializedLitMeshTemplateBodyLocal();
            return new std::string(std::move(s));
        }(),
        []() -> const std::string* {
            std::string s =
                "#ifndef FIREDODO_SM66_BINDLESS\n#define FIREDODO_SM66_BINDLESS 1\n#endif\n"
                "#define FIREDODO_SPEC_KIND 2\n"
                "#ifndef FIREDODO_SPEC_ALPHA_MASK\n#define FIREDODO_SPEC_ALPHA_MASK 1\n#endif\n";
            s += getSpecializedLitMeshTemplateBodyLocal();
            return new std::string(std::move(s));
        }(),
        []() -> const std::string* {
            std::string s =
                "#ifndef FIREDODO_SM66_BINDLESS\n#define FIREDODO_SM66_BINDLESS 1\n#endif\n"
                "#define FIREDODO_SPEC_KIND 3\n"
                "#ifndef FIREDODO_SPEC_ALPHA_MASK\n#define FIREDODO_SPEC_ALPHA_MASK 1\n#endif\n";
            s += getSpecializedLitMeshTemplateBodyLocal();
            return new std::string(std::move(s));
        }()
    };
    return sBindlessSpecHlsl[clampedKind]->c_str();
}

