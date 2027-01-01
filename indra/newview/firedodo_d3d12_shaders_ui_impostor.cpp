// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_shaders_ui_impostor.cpp
 * @brief Embedded HLSL shader sources for UI batching and Avatar Impostor Atlas (M1 split)
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_cutover_internal.h"

namespace firedodo_d3d12_cutover
{
    const char* firedodoGetFallbackUiBatchHlsl() noexcept
    {
        static const char* kFallbackUiBatchHlsl = R"(
cbuffer UiBatchConstants : register(b0)
{
    row_major float4x4 uOrthoProjection;
    float4 uUiTranslationAndScale;
    float4 uViewportAndColorGuard;
};

Texture2D<float4> tUiAtlas : register(t0);
SamplerState sLinearClamp : register(s0);

struct VSInput
{
    float2 position : POSITION;
    float2 uv       : TEXCOORD0;
    float4 color    : COLOR0;
};

struct VSOutput
{
    float4 positionCS : SV_Position;
    float2 uv         : TEXCOORD0;
    float4 color      : COLOR0;
};

VSOutput VSMain(VSInput input)
{
    VSOutput output;
    float2 scaledPos = input.position * uUiTranslationAndScale.zw + uUiTranslationAndScale.xy;
    output.positionCS = mul(uOrthoProjection, float4(scaledPos.x, scaledPos.y, 0.0f, 1.0f));
    output.uv = input.uv;
    output.color = input.color;
    return output;
}

float4 PSMain(VSOutput input) : SV_Target0
{
    float4 texSample;
    if (uViewportAndColorGuard.w > 2.5f)
    {
        uint width, height;
        tUiAtlas.GetDimensions(width, height);
        texSample = tUiAtlas.Load(int3(int2(frac(input.uv) * float2(width, height)), 0));
    }
    else
    {
        texSample = (uViewportAndColorGuard.w > 0.5f)
            ? tUiAtlas.Sample(sLinearClamp, input.uv)
            : float4(1.0f, 1.0f, 1.0f, 1.0f);
    }
    float outAlpha = input.color.a * texSample.a;
    if (outAlpha < 0.002f)
    {
        discard;
    }

    float3 vrgb = input.color.rgb;
    if (uViewportAndColorGuard.z > 0.5f && uViewportAndColorGuard.w > 0.5f)
    {
        float maxCh = max(vrgb.r, max(vrgb.g, vrgb.b));
        if (input.color.a > 0.25f && maxCh > 0.001f && maxCh < 0.11f)
        {
            vrgb = float3(0.90f, 0.92f, 0.95f);
        }
    }

    return float4(vrgb * texSample.rgb, outAlpha);
}
)";
        return kFallbackUiBatchHlsl;
    }
} // namespace firedodo_d3d12_cutover

const char* firedodoGetAvatarImpostorAtlasHlsl() noexcept
{
    static const std::string kAvatarImpostorAtlasHlsl = std::string(R"(
cbuffer BindlessPushCB : register(b0, space0)
{
    uint uDrawPacketIndex;
    uint uSrvHeapFrameBase;
    uint uPassModeAndFlags;
    uint uPassAux;
};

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
    float4 uTracingAndSeaElsewhere[21]; // nothing that is drawn here needs them
    float4 uWeatherDaylight; // the light under the clouds of the weather: rgb=on a white level surface (linear), w=how closed they are (0: the region's own light)
    float4 uWeatherDaylightShares; // x=share of it from the sky, y=share of the sun's disc that is seen, z=old skies: what is left of the sun where it is not sRGB, w=what the ground throws back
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

// Bound via Root SRV Parameter #3 (t0, space1) in bindlessSceneRootSig:
//   - Bake pass binds FiredodoGpuDrawPacket (192B stride)
//   - Billboard pass binds FiredodoAvatarImpostorGpuInstance (64B stride)
ByteAddressBuffer gParam3Raw : register(t0, space1);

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

struct FiredodoAvatarImpostorGpuInstance
{
    float4 centerCamRelAndHalfW;
    float4 prevCenterCamRelAndHalfH;
    float4 tintRGBA;
    uint   atlasSlot;
    float  avatarYawRad;
    uint   packedFlagsAndDither;
    uint   pad0;
};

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

float resolveImpostorWaterHeightAtWorldXY(float2 worldXY)
{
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
    return uLocalProbeCountAndParams.w;
}

FiredodoGpuDrawPacket loadImpostorBakePacket(uint pktIdx)
{
    const uint base = pktIdx * 192u;
    FiredodoGpuDrawPacket p;
    p.worldRow0         = asfloat(gParam3Raw.Load4(base +   0u));
    p.worldRow1         = asfloat(gParam3Raw.Load4(base +  16u));
    p.worldRow2         = asfloat(gParam3Raw.Load4(base +  32u));
    p.prevWorldRow0     = asfloat(gParam3Raw.Load4(base +  48u));
    p.prevWorldRow1     = asfloat(gParam3Raw.Load4(base +  64u));
    p.prevWorldRow2     = asfloat(gParam3Raw.Load4(base +  80u));
    p.baseColorFactor   = asfloat(gParam3Raw.Load4(base +  96u));
    p.materialParams    = asfloat(gParam3Raw.Load4(base + 112u));
    p.texCoordScaleBias = asfloat(gParam3Raw.Load4(base + 128u));
    p.pbrEmissiveRgb    = asfloat(gParam3Raw.Load4(base + 144u));
    p.srvHeapIndices    = gParam3Raw.Load4(base + 160u);
    p.metaPacked        = gParam3Raw.Load4(base + 176u);
    return p;
}

FiredodoAvatarImpostorGpuInstance loadImpostorGpuInstance(uint instIdx)
{
    const uint base = instIdx * 64u;
    FiredodoAvatarImpostorGpuInstance inst;
    inst.centerCamRelAndHalfW     = asfloat(gParam3Raw.Load4(base +  0u));
    inst.prevCenterCamRelAndHalfH = asfloat(gParam3Raw.Load4(base + 16u));
    inst.tintRGBA                 = asfloat(gParam3Raw.Load4(base + 32u));
    const uint4 tail              = gParam3Raw.Load4(base + 48u);
    inst.atlasSlot                = tail.x;
    inst.avatarYawRad             = asfloat(tail.y);
    inst.packedFlagsAndDither     = tail.z;
    inst.pad0                     = tail.w;
    return inst;
}

uint firedodoSamplerBankBase()
{
    return (uPassAux & 0x30u);
}

float firedodoSrgbToLinearChannel(float c)
{
    c = max(c, 0.0f);
    return (c <= 0.04045f) ? (c * (1.0f / 12.92f)) : pow((c + 0.055f) * (1.0f / 1.055f), 2.4f);
}

float3 firedodoSrgbToLinearRgb(float3 v)
{
    return float3(
        firedodoSrgbToLinearChannel(v.r),
        firedodoSrgbToLinearChannel(v.g),
        firedodoSrgbToLinearChannel(v.b));
}

float firedodoLinearToSrgbChannel(float c)
{
    c = saturate(c);
    return (c <= 0.0031308f) ? (c * 12.92f) : (1.055f * pow(c, 1.0f / 2.4f) - 0.055f);
}

float3 firedodoLinearToSrgbRgb(float3 v)
{
    return float3(
        firedodoLinearToSrgbChannel(v.r),
        firedodoLinearToSrgbChannel(v.g),
        firedodoLinearToSrgbChannel(v.b));
}

float3 firedodoSanitizeHdrRgb(float3 v)
{
    return any(isnan(v)) ? float3(0.0f, 0.0f, 0.0f) : clamp(v, 0.0f, 65504.0f);
}

float3 firedodoSdrDecodeRgb(float3 v)
{
    return firedodoSrgbToLinearRgb(v);
}

float2 encodeOctahedralUnorm(float3 n)
{
    const float invL1 = 1.0f / max(abs(n.x) + abs(n.y) + abs(n.z), 1e-8f);
    n *= invL1;
    if (n.z < 0.0f)
    {
        const float2 sgn = float2(n.x >= 0.0f ? 1.0f : -1.0f, n.y >= 0.0f ? 1.0f : -1.0f);
        n.xy = (1.0f - abs(n.yx)) * sgn;
    }
    return saturate(n.xy * 0.5f + 0.5f);
}

float3 decodeOctahedralNormal(float2 enc)
{
    const float2 f = enc * 2.0f - 1.0f;
    float3 n = float3(f.x, f.y, 1.0f - abs(f.x) - abs(f.y));
    if (n.z < 0.0f)
    {
        const float2 sgn = float2(n.x >= 0.0f ? 1.0f : -1.0f, n.y >= 0.0f ? 1.0f : -1.0f);
        n.xy = (1.0f - abs(n.yx)) * sgn;
    }
    const float lenSq = dot(n, n);
    return (lenSq > 1e-10f && isfinite(lenSq)) ? (n * rsqrt(lenSq)) : float3(0.0f, 0.0f, 1.0f);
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

void firedodoApplyImpostorBayerClip(float2 svPosXy, uint packedFlagsAndDither)
{
    const uint ditherCov255 = (packedFlagsAndDither >> 23u) & 0xFFu;
    if (ditherCov255 >= 1u && ditherCov255 <= 254u)
    {
        const float bayer = firedodoBayer4x4Threshold(svPosXy);
        const float cov = (float(ditherCov255) + 0.5f) * (1.0f / 255.0f);
        const bool invertDither = ((packedFlagsAndDither & 0x80000000u) != 0u) ||
                                  ((packedFlagsAndDither & 4u) != 0u);
        if (invertDither ? (bayer < (1.0f - cov)) : (bayer >= cov))
        {
            discard;
        }
    }
}
)") + std::string(R"(
bool usesAuthoredPbrMask(uint matFlags)
{
#ifdef FIREDODO_PBR_AUTHORED_MASK
    const bool enabled = true;
#else
    const bool enabled = ((uPassModeAndFlags & 512u) != 0u);
#endif
    return enabled && ((matFlags & 65536u) != 0u);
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

float computeSpecularAO(float NdotV, float ao, float roughness, uint waveFlags, float materialAo = 1.0f)
{
    if ((waveFlags & (1u << 14u)) != 0u) // kWaveCFlagDisableSpecularOcclusion
        return materialAo;
    return (ao < 0.9999f)
        ? saturate(pow(max(NdotV + ao, 1e-4f), exp2(-16.0f * roughness - 1.0f)) - 1.0f + ao)
        : 1.0f;
}

float firedodoSampleScreenGtao(float2 svPosXy)
{
    if (((uPassModeAndFlags & 262144u) != 0u) || ((uPassModeAndFlags & 0xFFu) >= 4u))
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
    Texture2D<float> gtaoTex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8226u];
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
    const float rawGtao = saturate(gtaoTex.SampleLevel(sClampUnbiased, uv, 0.0f));
    return lerp(1.0f, rawGtao, effect);
}

bool isCameraInWaterExclusion()
{
    return (uPlanarMirrorParams.w > 0.5f) || ((uPunctualAndWaveBCounts.w & 8u) != 0u);
}

void resolveImpostorStockWaterFogParams(
    out float3 outFogColorLin,
    out float outKdUnderwater,
    out float outKdAbove,
    out float outKs,
    out float outE0,
    out bool outCamUnderwater)
{
    const float camZ = uFrameCameraOriginAndTime.z;
    const float waterZ = resolveImpostorWaterHeightAtWorldXY(uFrameCameraOriginAndTime.xy);
    const bool waterParamsValid = ((uEepCelestialAndWaterFlags.w & 1u) != 0u);
    if (waterParamsValid)
    {
        outCamUnderwater = (uEepCelestialAndWaterFlags.z != 0u) || (camZ < waterZ);
        outFogColorLin = max(uEepWaterFogColorAndDensityRaw.xyz, 0.0f);
        const float rawDensity = max(uEepWaterFogColorAndDensityRaw.w, 0.0f);
        const float fogMod = uEepUnderwaterFogParams.y;
        outKdAbove = (uEepUnderwaterFogParams.x >= 0.0f) ? max(uEepUnderwaterFogParams.x, 0.0f) : rawDensity;
        outKdUnderwater = (rawDensity > 0.0f)
            ? ((fogMod > 0.0f) ? pow(abs(rawDensity), clamp(fogMod, 0.0f, 10.0f)) : rawDensity)
            : 0.0f;
        outKs = max(uEepUnderwaterFogParams.z, 0.0f);
        outE0 = outCamUnderwater
            ? max(uEepUnderwaterFogParams.w, max(waterZ - camZ, 0.0f))
            : 0.0f;
    }
    else
    {
        outCamUnderwater = (camZ < waterZ);
        outFogColorLin = firedodoSrgbToLinearRgb(max(uEepWaterFogColorAndDensity.xyz, 0.0f));
        const float rawDensity = max(uEepWaterFogColorAndDensity.w, 0.0f);
        outKdAbove = rawDensity;
        outKdUnderwater = rawDensity;
        outKs = 1.0f / max(uPbrSelectedWorldLightAndLightnormY.w, 0.3f);
        outE0 = outCamUnderwater ? max(waterZ - camZ, 0.0f) : 0.0f;
    }
}

float3 applyImpostorStockWaterFogStepLinear(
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
    const uint shSlot = (uGlobalSrvSlots.x != 0u) ? min(uGlobalSrvSlots.x, 32767u) : 5u;
    Texture2DArray<float> shTex = ResourceDescriptorHeap[uSrvHeapFrameBase + shSlot];
    uint shW = 0u, shH = 0u, shSlices = 0u;
    shTex.GetDimensions(shW, shH, shSlices);
    return (shW > 0u) ? float(shW) : 4096.0f;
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
    // R79 (Section 4 #6): Hardware 2x2 bilinear comparison PCF via SamplerComparisonState slot 6.
    const uint shSlot = (uGlobalSrvSlots.x != 0u) ? min(uGlobalSrvSlots.x, 32767u) : 5u;
    Texture2DArray<float> shTex = ResourceDescriptorHeap[uSrvHeapFrameBase + shSlot];
    SamplerComparisonState sShadowCmp = SamplerDescriptorHeap[firedodoSamplerBankBase() + 6u];
    return shTex.SampleCmpLevelZero(sShadowCmp, float3(shadowUv, float(cascadeIdx)), refZ);
}
)") + std::string(R"(
float firedodoSampleShadowCascadePcf(
    float3 proj,
    int cascadeIdx,
    float NdotL,
    float extraReceiverBias,
    float shadowDim,
    bool applyOuterBorderFade,
    float2 screenPosXy)
{
    const float2 shadowUv = float2(proj.x * 0.5f + 0.5f, 0.5f - proj.y * 0.5f);
    if (shadowUv.x < 0.002f || shadowUv.x > 0.998f ||
        shadowUv.y < 0.002f || shadowUv.y > 0.998f ||
        proj.z <= 0.0f || proj.z >= 1.0f)
    {
        return 1.0f;
    }
    float borderFade = 1.0f;
    if (applyOuterBorderFade)
    {
        const float borderDist = min(min(shadowUv.x, 1.0f - shadowUv.x), min(shadowUv.y, 1.0f - shadowUv.y));
        borderFade = smoothstep(0.004f, 0.060f, borderDist);
    }
    const float shadowStrength = saturate(uShadowParams.z) * borderFade;
    const float invShadowDim = rcp(max(shadowDim, 1.0f));
    const float cascadeInvRad = max(length(uCsmViewProj[cascadeIdx][0].xyz), 1e-4f);
    const float texelMeters = (2.0f * rcp(cascadeInvRad)) * invShadowDim;
    const float zScaleNdcPerMeter = max(length(uCsmViewProj[cascadeIdx][2].xyz), 1e-6f);
    const float cBiasNorm = (cascadeIdx == 0) ? 1.0f
        : ((cascadeIdx == 1) ? 0.45f : ((cascadeIdx == 2) ? 0.44f : 0.40f));
    const float maxBiasMeters = (cascadeIdx == 0) ? 0.08f
        : ((cascadeIdx == 1) ? 0.14f : ((cascadeIdx == 2) ? 0.22f : 0.30f));
    const float rawBiasMeters = texelMeters * (0.75f + 1.50f * saturate(1.0f - NdotL)) * cBiasNorm + 0.004f;
    const float biasMeters = min(rawBiasMeters, maxBiasMeters);
    const float baseBiasNdc = clamp(biasMeters * zScaleNdcPerMeter, 0.00002f, 0.0025f);
    const float bias = baseBiasNdc + extraReceiverBias * cBiasNorm;
    if ((uPunctualAndWaveBCounts.w & 524288u) != 0u)
    {
        const float penumbraScale = clamp(uRtxShadowParams.x, 0.0f, 2.5f);

        float rTexels = 0.45f;
        if (penumbraScale > 0.01f)
        {
            if (cascadeIdx <= 1)
            {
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
}

float computeDirectionalShadowFactor(float3 proj, float NdotL, float extraReceiverBias, float2 screenPosXy)
{
    if (NdotL <= 1e-4f || uShadowParams.x < 0.5f)
    {
        return 1.0f;
    }
    return firedodoSampleShadowCascadePcf(proj, 0, NdotL, extraReceiverBias, firedodoResolveShadowMapDim(), true, screenPosXy);
}

float computeDirectionalShadowFactorCsm(
    float3 worldCamRel,
    float3 baseOffsetWS,
    float3 legacyProj,
    float NdotL,
    float extraReceiverBias,
    float2 screenPosXy)
{
    if (NdotL <= 1e-4f || uShadowParams.x < 0.5f)
    {
        return 1.0f;
    }
    if ((uPunctualAndWaveBCounts.w & 1u) == 0u)
    {
        return computeDirectionalShadowFactor(legacyProj, NdotL, extraReceiverBias, screenPosXy);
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
        NdotL,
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
                NdotL,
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
    const float rough = max(perceptualRoughness, 8.0f / 255.0f);
    const float a = rough * rough;
    const float a2 = a * a;
    const float3 hv = l + v;
    const float3 h = dot(hv, hv) > 1e-20f ? normalize(hv) : n;
    nl = clamp(dot(n, l), 0.001f, 1.0f);
    const float nv = clamp(abs(dot(n, v)), 0.001f, 1.0f);
    const float nh = saturate(dot(n, h));
    const float vh = saturate(dot(v, h));
    const float r90 = saturate(max(sc.r, max(sc.g, sc.b)) * 25.0f);
    const float3 F = sc + (r90 - sc) * pow(1.0f - vh, 5.0f);
    const float G = (2.0f * nl / (nl + sqrt(a2 + (1.0f - a2) * nl * nl))) *
                    (2.0f * nv / (nv + sqrt(a2 + (1.0f - a2) * nv * nv)));
    const float f = (nh * a2 - nh) * nh + 1.0f;
    const float D = a2 / (3.141592653589793f * f * f);
    diff = (1.0f - F) * dc / 3.141592653589793f;
    spec = F * G * D / (4.0f * nl * nv);
}

struct FiredodoGpuPunctualLight
{
    float4 posCamRelAndRadius;
    float4 colorLinearAndFalloff;
    float4 spotDirAndCosCutoff;
    float4 projParams;
    row_major float4x4 worldCamRelToProjUvClip;
};

// R79 (A6): Unit quaternion rotation helper for oriented box reflection probes.
float3 firedodoQuatRotate(float4 q, float3 v)
{
    const float3 t = 2.0f * cross(q.xyz, v);
    return v + q.w * t + cross(q.xyz, t);
}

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

)") + std::string(R"(
// The light under the clouds of the weather, copied from firedodoGetWeatherDaylightSharedHlsl()
#ifndef FIREDODO_SM66_BINDLESS
#define FIREDODO_SM66_BINDLESS 1 // there is no other kind of this shader
#endif
// weather-deck-copy-begin
// How bright a closed deck of clouds is in a direction, as a share of a white level surface below it
float firedodoOvercastDome(float up)
{
    return 0.50f + 0.75f * saturate(up);
}

// What is seen in a direction under the deck: the deck, and below the horizon the ground that it lights
float3 firedodoOvercastSky(float3 dir)
{
    const float share = (dir.z >= 0.0f)
        ? firedodoOvercastDome(dir.z)
        : lerp(0.50f, uWeatherDaylightShares.w, saturate(-dir.z * 2.5f));
    return uWeatherDaylight.rgb * share;
}

// The light from all of that on a white surface, without what is left of the sun. up: z of its normal
float3 firedodoOvercastLight(float up)
{
    const float fromDeck = 0.41f + up * (0.50f + 0.09f * up);
    const float fromGround = uWeatherDaylightShares.w * 0.5f * (1.0f - up);
    return uWeatherDaylight.rgb * (uWeatherDaylightShares.x * fromDeck + fromGround);
}

// How much a layer of the roof map covers of the sky over a place that is so far below it (x), and how much of a roof it
// is there (y). rise: how fast the two come, per metre.
float2 firedodoUnderLayer(float below, float share, float2 rise)
{
    // Something small and high up, a platform or a ship in the air, leaves the sky open at the sides.
    return saturate(below * rise) * (share * (1.0f - smoothstep(20.0f, 60.0f, below)));
}

// x: how much of the sky is seen from here, 1 outdoors and 0 in a room. y: how much of a roof there is above, a pier or
// a tree too. The roof map tells (CSWeatherSkyOpenness): finely up to 32 m from the camera, coarsely up to 90 m.
// facing: the normal, so that the outside and the inside of a wall are told apart. leaves: a tree gets darker little by
// little from its top. In a room the light is the same all the way up to the ceiling.
float2 firedodoEvalSkyAndRoof(float3 worldPos, float3 facing, bool leaves)
{
#ifdef FIREDODO_SM66_BINDLESS
    if ((uint(uWeatherSurfaceParams.w + 0.5f) & 8u) == 0u || uWeatherShelterBounds.w <= 1.0f)
    {
        return float2(1.0f, 0.0f);
    }
    const float2 fromMiddle = worldPos.xy - uWeatherShelterBounds.xy;
    const float knownFar = saturate((90.0f - max(abs(fromMiddle.x), abs(fromMiddle.y))) * (1.0f / 8.0f));
    if (knownFar <= 0.0f)
    {
        return float2(1.0f, 0.0f);
    }
    float2 at = float2(fromMiddle.x + facing.x * 1.1f, -fromMiddle.y - facing.y * 1.1f) * 2.0f + 63.5f;
    const float known = saturate((63.5f - max(abs(at.x - 63.5f), abs(at.y - 63.5f))) * (1.0f / 12.0f));
    // What faces up may be the roof itself. A wall is not, so it lies under the roof all the way up to the ceiling.
    const float z = worldPos.z - 0.3f * (1.0f - saturate(facing.z));
    const float2 rise = float2(4.0f, leaves ? 1.0f : 4.0f);
    Texture2D<float> roofs = ResourceDescriptorHeap[uSrvHeapFrameBase + 8252u];
    int2 corner = int2(floor(at));
    float2 along = at - float2(corner);
    float2 cover = float2(0.0f, 0.0f);
    [branch]
    if (known > 0.0f)
    {
        [unroll]
        for (int i = 0; i < 4; ++i)
        {
            const int2 next = int2(i & 1, i >> 1);
            const int2 cell = clamp(corner + next, int2(0, 0), int2(127, 127));
            float2 above = float2(0.0f, 0.0f);
            [unroll]
            for (int layer = 0; layer < 3; ++layer)
            {
                const uint roof = uint(roofs.Load(int3(cell + int2(layer & 1, layer >> 1) * 128, 1)) + 0.5f);
                const float height = uWeatherShelterBounds.z - float((roof >> 6u) & 4095u) * (192.0f / 4095.0f);
                above = max(above, firedodoUnderLayer(height - float(roof & 63u) * (4.0f / 63.0f) - z, float(roof >> 18u) * (1.0f / 63.0f), rise));
            }
            const float weight = ((next.x == 0) ? (1.0f - along.x) : along.x) * ((next.y == 0) ? (1.0f - along.y) : along.y);
            cover += weight * above;
        }
        cover = known * smoothstep(0.30f, 0.75f, cover);
    }
    [branch]
    if (known < 1.0f)
    {
        // Places 2 m apart, at even metres in the region. Each has a layer that covers a part and one that covers all.
        // Their heights are coarser too, so a ceiling needs more room to lie under its own roof.
        const float zFar = z - 0.4f * saturate(-facing.z);
        at = (worldPos.xy + facing.xy * 2.0f - 0.25f) * 0.5f - floor((uWeatherShelterBounds.xy + 0.03f) * 0.5f) + 64.0f;
        corner = int2(floor(at));
        along = at - float2(corner);
        float2 further = float2(0.0f, 0.0f);
        [unroll]
        for (int j = 0; j < 4; ++j)
        {
            const int2 next = int2(j & 1, j >> 1);
            const uint roof = uint(roofs.Load(int3(clamp(corner + next, int2(0, 0), int2(127, 127)) + 128, 1)) + 0.5f);
            const float2 below = uWeatherShelterBounds.z - 48.0f - float2(float((roof >> 9u) & 511u), float(roof & 511u)) * 0.25f - zFar;
            const float2 above = max(
                firedodoUnderLayer(below.x, float(roof >> 18u) * (1.0f / 63.0f), rise),
                firedodoUnderLayer(below.y, ((roof & 511u) != 0u) ? 1.0f : 0.0f, rise));
            const float weight = ((next.x == 0) ? (1.0f - along.x) : along.x) * ((next.y == 0) ? (1.0f - along.y) : along.y);
            further += weight * above;
        }
        // What is dark here reaches further out, or the places outside a wall would light up the corners of the room.
        cover += (1.0f - known) * knownFar * smoothstep(0.30f, 0.60f, further);
    }
    return float2(1.0f - cover.x, cover.y);
#else
    return float2(1.0f, 0.0f);
#endif
}

float firedodoEvalSkyOpenness(float3 worldPos, float3 facing)
{
    return firedodoEvalSkyAndRoof(worldPos, facing, false).x;
}

// Light that is the same everywhere (the region's own, or what a probe has caught) knows nothing of a roof. When it was
// taken outdoors only the part that comes in from the sides gets in under one. Else the dry ground under a pier or a
// tree shines beside the wet ground around it. Light that was taken in the room itself is right already.
// roof: y from above, times how closed the sky is. taken: where the light was taken, in the region.
float firedodoLightUnderRoof(float roof, float3 taken)
{
    float left = 1.0f;
    [branch]
    if (roof > 0.0f)
    {
        left -= 0.5f * roof * firedodoEvalSkyOpenness(taken, float3(0.0f, 0.0f, 0.0f));
    }
    return left;
}
// weather-deck-copy-end
)") + std::string(R"(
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
        const float3 lRel = isBox ? firedodoQuatRotate(pInvQuat, relPos) : relPos;
        float normDist = isBox
            ? max(abs(lRel.x) / pExt.x, max(abs(lRel.y) / pExt.y, abs(lRel.z) / pExt.z))
            : (length(relPos) / pRadius);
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
            accumIrr += targetIrr * (w * firedodoLightUnderRoof(underRoof, pCenter + uFrameCameraOriginAndTime.xyz));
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
    const uint lightCount = min(uPunctualAndWaveBCounts.x, 512u);
    if (lightCount == 0u)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    StructuredBuffer<FiredodoGpuPunctualLight> gPunctualLights = ResourceDescriptorHeap[uSrvHeapFrameBase + 8212u];
    SamplerState sClampUnbiased = SamplerDescriptorHeap[firedodoSamplerBankBase() + 8u];

    const bool isPlanarMirrorPass = ((uPassModeAndFlags & 262144u) != 0u);
    bool useClusteredLoop =
        ((uPunctualAndWaveBCounts.w & 131072u) != 0u) &&
        !isPlanarMirrorPass;
    uint clusterOffset = 0u;
    uint iterCount = isPlanarMirrorPass ? min(lightCount, 6u) : min(lightCount, 128u);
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
        if (!isTwoSidedCard && unnormNdotL <= 0.0f && (!isProjector || projParams.y <= 1e-4f))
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
            if (projClip.w <= 1e-5f)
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
        const float effNdotL = isTwoSidedCard ? lerp(0.30f, 1.0f, abs(rawNdotL)) : saturate(rawNdotL);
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
            if (projAmbiance > 1e-4f)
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
            if (projAmbiance > 1e-4f)
            {
                totalLit += linearAlbedo * baseRad * (projAmbiance * 0.55f);
            }
        }
    }
    return totalLit;
}

// ============================================================================
// 1. SL-Faithful 1-View 512x512 Perspective Avatar Impostor Atlas Bake Shaders
// ============================================================================
struct VSImpostorBakeIn
{
    float3 position : POSITION;
    float3 normal   : NORMAL;
    float2 uv       : TEXCOORD0;
    float4 color    : COLOR0;
};

struct VSImpostorBakeOut
{
    float4 positionCS : SV_Position;
    float3 worldPos   : TEXCOORD0;
    float3 normalWS   : TEXCOORD1;
    float2 uv         : TEXCOORD2;
    float4 color      : COLOR0;
};

struct PSImpostorBakeOut
{
    float4 albedoAlpha : SV_Target0; // R8G8B8A8_UNORM: Pass A = (srgbBase, 1.0), Pass B = premul (srgbBase*a, a)
    float4 normalData  : SV_Target1; // R10G10B10A2_UNORM: .rg = Oct(N_local), .b = roughness, .a = flags2b/3.0
};

VSImpostorBakeOut VSImpostorBakeMain(VSImpostorBakeIn input)
{
    VSImpostorBakeOut o;
    const FiredodoGpuDrawPacket pkt = loadImpostorBakePacket(uDrawPacketIndex);
    const precise float4 localPos4 = float4(input.position, 1.0f);
    const precise float3 worldPos = float3(
        dot(pkt.worldRow0, localPos4),
        dot(pkt.worldRow1, localPos4),
        dot(pkt.worldRow2, localPos4));
    o.positionCS = mul(uUnjitteredViewProj, float4(worldPos, 1.0f));
    o.worldPos = worldPos;

    const float3 rawN = float3(
        dot(pkt.worldRow0.xyz, input.normal),
        dot(pkt.worldRow1.xyz, input.normal),
        dot(pkt.worldRow2.xyz, input.normal));
    const float nLenSq = dot(rawN, rawN);
    o.normalWS = (nLenSq > 1e-10f && isfinite(nLenSq))
        ? (rawN * rsqrt(nLenSq))
        : float3(0.0f, 0.0f, 1.0f);
    o.uv = firedodoApplyDrawTexMatrix2x3(pkt, input.uv);
    o.color = input.color;
    return o;
}
)") + std::string(R"(
PSImpostorBakeOut PSImpostorBakeMain(VSImpostorBakeOut input)
{
    const float2 uvDx = ddx(input.uv);
    const float2 uvDy = ddy(input.uv);
    const float3 dPosDx = ddx(input.worldPos);
    const float3 dPosDy = ddy(input.worldPos);

    const FiredodoGpuDrawPacket pkt = loadImpostorBakePacket(uDrawPacketIndex);
    const uint lowMetaFlags = (pkt.metaPacked.y & 0x007FFFFFu);
    const uint matFlags = (lowMetaFlags != 0u)
        ? lowMetaFlags
        : (((uint)(pkt.texCoordScaleBias.w + 0.5f)) & 0x007FFFFFu);
    const float alphaCutoff = pkt.texCoordScaleBias.z;

    const bool isJellyDoll = ((uPassModeAndFlags & 4096u) != 0u) || ((matFlags & (1u << 21u)) != 0u);
    const bool isSoftAlphaPass = !isJellyDoll && (((uPassModeAndFlags & 8192u) != 0u) || (alphaCutoff < 0.0f));
    const bool isGltfPbr = ((matFlags & 32u) != 0u);

    float3 N_ws = input.normalWS;
    const float nLenSq = dot(N_ws, N_ws);
    N_ws = (nLenSq > 1e-10f && isfinite(nLenSq)) ? (N_ws * rsqrt(nLenSq)) : float3(0.0f, 0.0f, 1.0f);

    // Ensure two-sided clothing / hair cards face toward the perspective bake camera (-fwd = cross(right, up))
    const float3 bakeRight = uUnjitteredViewProj[0].xyz;
    const float3 bakeUp    = uUnjitteredViewProj[1].xyz;
    const float3 bakeViewVec = cross(bakeRight, bakeUp);
    if (dot(bakeViewVec, bakeViewVec) > 1e-12f && dot(N_ws, bakeViewVec) < 0.0f)
    {
        N_ws = -N_ws;
    }

    float3 linBaseColor = firedodoSrgbToLinearRgb(float3(0.85f, 0.85f, 0.88f));
    float roughness = 0.52f;
    float outAlpha = 1.0f;
    bool isUnlit = false;
    bool isMetal = false;

    if (isJellyDoll)
    {
        linBaseColor = firedodoSrgbToLinearRgb(saturate(pkt.baseColorFactor.rgb));
        roughness = 1.0f;
        isUnlit = true;
    }
    else
    {
        const uint bankBase = firedodoSamplerBankBase();
        Texture2D<float4> albedoTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(pkt.srvHeapIndices.x, 32767u))];
        SamplerState albedoSamp = SamplerDescriptorHeap[NonUniformResourceIndex(bankBase + (pkt.metaPacked.x & 7u))];
        const float4 texSample = albedoTex.SampleGrad(albedoSamp, input.uv, uvDx, uvDy);

        if (!isSoftAlphaPass && usesAuthoredPbrMask(matFlags))
        {
            const float effCut = (alphaCutoff > 0.0f) ? alphaCutoff : 0.5f;
            if ((texSample.a * pkt.baseColorFactor.a) < effCut)
            {
                discard;
            }
        }
        else if (isSoftAlphaPass)
        {
            const float alpha = saturate(texSample.a * input.color.a * pkt.baseColorFactor.a);
            if (alpha < (1.0f / 255.0f))
            {
                discard;
            }
            outAlpha = alpha;
        }
        else if (alphaCutoff > 0.0f || (matFlags & (256u | 512u)) != 0u)
        {
            const float alpha = texSample.a * input.color.a * pkt.baseColorFactor.a;
            const float effCut = (alphaCutoff > 0.0f) ? alphaCutoff : 0.35f;
            if (alpha < effCut)
            {
                discard;
            }
        }

        if (isGltfPbr)
        {
            float3 linAlbedo = firedodoSrgbToLinearRgb(texSample.rgb) *
                               max(input.color.rgb, 0.0f) *
                               max(pkt.baseColorFactor.rgb, 0.0f);
            if (isBindlessPbrEmissiveRgbActive() && (matFlags & 32768u) != 0u)
            {
                if (pkt.pbrEmissiveRgb.w == 3.0f)
                {
                    linAlbedo += firedodoSrgbToLinearRgb(texSample.rgb) * max(pkt.pbrEmissiveRgb.rgb, 0.0f);
                }
                else if (pkt.pbrEmissiveRgb.w > 1.5f && (matFlags & 4u) != 0u)
                {
                    Texture2D<float4> emTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(pkt.srvHeapIndices.w, 32767u))];
                    SamplerState emSamp = SamplerDescriptorHeap[NonUniformResourceIndex(bankBase + ((pkt.metaPacked.x >> 24u) & 7u))];
                    const float3 emSrgb = emTex.SampleGrad(emSamp, input.uv, uvDx, uvDy).rgb;
                    linAlbedo += firedodoSrgbToLinearRgb(emSrgb) * max(pkt.pbrEmissiveRgb.rgb, 0.0f);
                }
                else if (pkt.pbrEmissiveRgb.w > 0.5f && pkt.pbrEmissiveRgb.w <= 1.5f)
                {
                    linAlbedo += max(pkt.pbrEmissiveRgb.rgb, 0.0f);
                }
            }
            linBaseColor = saturate(linAlbedo);
        }
        else
        {
            const float3 srgbDiff = saturate(texSample.rgb * max(input.color.rgb, 0.0f) * max(pkt.baseColorFactor.rgb, 0.0f));
            linBaseColor = firedodoSrgbToLinearRgb(srgbDiff);
            if (pkt.materialParams.z > 0.0f && (matFlags & 1024u) != 0u)
            {
                linBaseColor = saturate(linBaseColor + linBaseColor * (pkt.materialParams.z * saturate(texSample.a)));
            }
        }

        isUnlit = ((matFlags & 0x00100000u) != 0u);
        roughness = isGltfPbr ? saturate(pkt.materialParams.x) : clamp(pkt.materialParams.x, 0.04f, 1.0f);
        float metallic = isGltfPbr ? saturate(pkt.materialParams.y) : 0.0f;

        if ((matFlags & 2u) != 0u)
        {
            Texture2D<float4> ormTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(pkt.srvHeapIndices.z, 32767u))];
            SamplerState ormSamp = SamplerDescriptorHeap[NonUniformResourceIndex(bankBase + ((pkt.metaPacked.x >> 16u) & 7u))];
            const float4 ormSample = ormTex.SampleGrad(ormSamp, input.uv, uvDx, uvDy);
            roughness = saturate(roughness * ormSample.g);
            metallic = isGltfPbr ? saturate(metallic * ormSample.b) : 0.0f;
            if (isGltfPbr)
            {
                linBaseColor *= lerp(1.0f, saturate(ormSample.r), 0.5f);
            }
        }
        else if ((matFlags & 4096u) != 0u)
        {
            metallic = 0.0f;
            roughness = clamp(roughness, 0.08f, 0.85f);
        }
        else if ((matFlags & 8u) != 0u)
        {
            Texture2D<float4> specTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(pkt.srvHeapIndices.z, 32767u))];
            SamplerState specSamp = SamplerDescriptorHeap[NonUniformResourceIndex(bankBase + ((pkt.metaPacked.x >> 16u) & 7u))];
            const float legacyGloss = saturate((1.0f - roughness) * specTex.SampleGrad(specSamp, input.uv, uvDx, uvDy).a);
            roughness = clamp(1.0f - legacyGloss * 0.88f, 0.08f, 1.0f);
            metallic = 0.0f;
        }

        if (!isUnlit && (matFlags & 1u) != 0u)
        {
            const float2 normUv = input.uv * pkt.texCoordScaleBias.xy;
            const float2 dNormDx = uvDx * pkt.texCoordScaleBias.xy;
            const float2 dNormDy = uvDy * pkt.texCoordScaleBias.xy;
            Texture2D<float4> normTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(pkt.srvHeapIndices.y, 32767u))];
            SamplerState normSamp = SamplerDescriptorHeap[NonUniformResourceIndex(bankBase + (pkt.metaPacked.x & 7u))];
            const float2 nXY = (normTex.SampleGrad(normSamp, normUv, dNormDx, dNormDy).xy * 2.0f - 1.0f) * 0.65f;
            if (dot(nXY, nXY) > 1e-5f)
            {
                const float nZ = sqrt(saturate(1.0f - dot(nXY, nXY)));
                const float3 dp2perp = cross(dPosDy, N_ws);
                const float3 dp1perp = cross(N_ws, dPosDx);
                const float3 T = dp2perp * dNormDx.x + dp1perp * dNormDy.x;
                const float3 B = dp2perp * dNormDx.y + dp1perp * dNormDy.y;
                const float maxTB = max(dot(T, T), dot(B, B));
                if (maxTB > 1e-24f && isfinite(maxTB))
                {
                    const float3 pertN = N_ws * max(nZ, 0.25f) + (T * nXY.x + B * nXY.y) * rsqrt(maxTB);
                    const float pLenSq = dot(pertN, pertN);
                    if (pLenSq > 1e-6f && isfinite(pLenSq))
                    {
                        N_ws = pertN * rsqrt(pLenSq);
                    }
                }
            }
        }

        roughness = isUnlit ? 1.0f : clamp(roughness, 0.04f, 1.0f);
        isMetal = (!isUnlit && isGltfPbr && metallic >= 0.5f);
    }

    // Rotate world normal by -baseYawRad into avatar-yaw-local space
    float2 csBase = uFrameCameraOriginAndTime.xy;
    const float csLenSq = dot(csBase, csBase);
    csBase = (csLenSq > 1e-6f && isfinite(csLenSq)) ? (csBase * rsqrt(csLenSq)) : float2(1.0f, 0.0f);
    const float3 N_local = isUnlit
        ? float3(0.0f, 0.0f, 1.0f)
        : normalize(float3(
              N_ws.x * csBase.x + N_ws.y * csBase.y,
             -N_ws.x * csBase.y + N_ws.y * csBase.x,
              N_ws.z));

    const uint flags2b = (isUnlit ? 1u : 0u) | (isMetal ? 2u : 0u);
    PSImpostorBakeOut outBake;
    // impostorAlbedoAtlas RTV & SRV use R8G8B8A8_UNORM_SRGB (hardware linear<->sRGB): output linear RGB directly
    outBake.albedoAlpha = isSoftAlphaPass
        ? float4(linBaseColor * outAlpha, outAlpha)
        : float4(linBaseColor, 1.0f);
    outBake.normalData  = float4(encodeOctahedralUnorm(N_local), roughness, float(flags2b) * (1.0f / 3.0f));
    return outBake;
}
)") + std::string(R"(
// ============================================================================
// 2. SL-Faithful 1-View 512x512 Avatar Impostor Billboard Shaders
// ============================================================================
struct VSAvatarImpostorOut
{
    float4 positionCS               : SV_Position;
    float2 localUv                  : TEXCOORD0;
    float3 worldCamRel              : TEXCOORD1;
    float4 currClip                 : TEXCOORD2;
    float4 prevClip                 : TEXCOORD3;
    float4 shadowPosCSAndPush       : TEXCOORD4;
    nointerpolation uint4  tileMeta : TEXCOORD5; // x=slot(0..255), y=0, z=packedFlags, w=asuint(avatarYawRad)
    nointerpolation float4 tintRGBA : TEXCOORD6;
};

struct PSPrepassMrtOut
{
    float2 velocityPx    : SV_Target0; // R16G16_FLOAT
    float4 thinGBuffer   : SV_Target1; // R10G10B10A2_UNORM
    float4 primaryAlbedo : SV_Target2; // R8G8B8A8_UNORM: .rgb = sRGB albedo, .a = packed flags
};

VSAvatarImpostorOut buildAvatarImpostorQuadVertex(uint vertexId, uint instanceId, bool forceShadowPass)
{
    VSAvatarImpostorOut o;
    const uint instIdx = uDrawPacketIndex + instanceId;
    const FiredodoAvatarImpostorGpuInstance inst = loadImpostorGpuInstance(instIdx);

    const float3 centerCamRel     = inst.centerCamRelAndHalfW.xyz;
    const float  halfW            = max(inst.centerCamRelAndHalfW.w, 0.05f);
    const float3 prevCenterCamRel = inst.prevCenterCamRelAndHalfH.xyz;
    const float  halfH            = max(inst.prevCenterCamRelAndHalfH.w, 0.05f);
    const bool   isShadowPass     = forceShadowPass || ((uPassModeAndFlags & 0xFFu) == 2u);

    const float3 L_vs = (uPbrSelectedLightAndClassicMode.w >= 0.0f &&
                         dot(uPbrSelectedWorldLightAndLightnormY.xyz, uPbrSelectedWorldLightAndLightnormY.xyz) > 1e-12f)
        ? normalize(uPbrSelectedWorldLightAndLightnormY.xyz)
        : ((dot(uFrameSunDirAndIntensity.xyz, uFrameSunDirAndIntensity.xyz) > 1e-12f)
            ? normalize(uFrameSunDirAndIntensity.xyz)
            : float3(0.35f, 0.45f, 0.82f));

    // Round 119 + Round 121 (BUG-01 + Alternativ B): Select one of 13 high-res hemisphere views
    // packed inside the 2048x1024 atlas tile:
    //   0..7:  Eye-level (0 deg elev, 8x 384x512, every 45 deg around inst.avatarYawRad)
    //   8..11: Elevated (45 deg elev, 4x 256x340, 0/90/180/270 deg around inst.avatarYawRad)
    //   12:    Pure top-down zenith (90 deg overhead, 1x 344x344, world-aligned to avatarYawRad)
    const float safeAvatarYaw = isfinite(inst.avatarYawRad) ? inst.avatarYawRad : 0.0f;
    const float3 toViewer3D = isShadowPass ? L_vs : -centerCamRel;
    const float toViewer3DLenSq = dot(toViewer3D, toViewer3D);
    const float sinElev = (toViewer3DLenSq > 1e-8f && isfinite(toViewer3DLenSq))
        ? (toViewer3D.z * rsqrt(toViewer3DLenSq))
        : 0.0f;

    uint selectedView = 0u;
    if (sinElev >= 0.92387953f) // >= 67.5 deg elevation -> zenith top-down view
    {
        selectedView = 12u;
    }
    else
    {
        const float2 toViewerXY = toViewer3D.xy;
        const float toViewerXyLenSq = dot(toViewerXY, toViewerXY);
        const float viewerAzimuth = (toViewerXyLenSq > 1e-8f && isfinite(toViewerXyLenSq))
            ? atan2(toViewerXY.y, toViewerXY.x)
            : safeAvatarYaw;
        const float relYaw = viewerAzimuth - safeAvatarYaw;
        if (sinElev >= 0.42261826f) // 25..67.5 deg elevation -> 45 deg elevated ring
        {
            const float wrapped4 = frac(relYaw * (1.0f / 6.2831853071795865f) + 0.125f);
            selectedView = 8u + (uint(floor(wrapped4 * 4.0f)) & 3u);
        }
        else
        {
            const float wrapped8 = frac(relYaw * (1.0f / 6.2831853071795865f) + 0.0625f);
            selectedView = uint(floor(wrapped8 * 8.0f)) & 7u;
        }
    }

    float quadHalfW = halfW;
    float quadHalfH = halfH;
    if (selectedView == 12u)
    {
        quadHalfH = halfW;
    }
    else if (selectedView >= 8u)
    {
        quadHalfH = max(halfH, 0.70710678f * (halfH + halfW));
    }

    const float dist3DSq = dot(centerCamRel, centerCamRel);
    const float3 fwd = (dist3DSq > 1e-8f && isfinite(dist3DSq))
        ? (centerCamRel * rsqrt(dist3DSq))
        : float3(1.0f, 0.0f, 0.0f);

    float3 billboardRight;
    float3 billboardUp = float3(0.0f, 0.0f, 1.0f);

    if (selectedView == 12u)
    {
        // Pure top-down zenith view: align quad axes to the avatar's world-horizontal forward/right
        // projected perpendicular to the view/sun ray so 360-degree overhead orbiting is seamless.
        const float3 rayFwd = isShadowPass ? -L_vs : fwd;
        float sinAvY = 0.0f, cosAvY = 1.0f;
        sincos(safeAvatarYaw, sinAvY, cosAvY);
        const float3 avFwd = float3(cosAvY, sinAvY, 0.0f);
        const float3 projUp = avFwd - rayFwd * dot(avFwd, rayFwd);
        const float projUpLenSq = dot(projUp, projUp);
        billboardUp = (projUpLenSq > 1e-8f && isfinite(projUpLenSq))
            ? (projUp * rsqrt(projUpLenSq))
            : avFwd;
        const float3 rawR = cross(rayFwd, billboardUp);
        const float rawRLenSq = dot(rawR, rawR);
        billboardRight = (rawRLenSq > 1e-8f && isfinite(rawRLenSq))
            ? (rawR * rsqrt(rawRLenSq))
            : float3(sinAvY, -cosAvY, 0.0f);
    }
    else if (isShadowPass)
    {
        const float2 sunXY = L_vs.xy;
        const float sunLenSq = dot(sunXY, sunXY);
        const float2 faceDirXY = (sunLenSq > 1e-8f) ? (sunXY * rsqrt(sunLenSq)) : float2(1.0f, 0.0f);
        billboardRight = float3(-faceDirXY.y, faceDirXY.x, 0.0f);
        const float gentleSunPitch = smoothstep(0.65f, 0.96f, abs(L_vs.z)) * 0.40f;
        if (gentleSunPitch > 1e-4f)
        {
            const float3 sunAlignedUp = cross(L_vs, billboardRight);
            if (dot(sunAlignedUp, sunAlignedUp) > 1e-8f)
            {
                billboardUp = normalize(lerp(float3(0.0f, 0.0f, 1.0f), normalize(sunAlignedUp), gentleSunPitch));
            }
        }
    }
    else
    {
        float3 rawCamUp = float3(uMainInvViewProj[0][1], uMainInvViewProj[1][1], uMainInvViewProj[2][1]);
        float camUpLenSq = dot(rawCamUp, rawCamUp);
        if (!(camUpLenSq > 1e-8f && isfinite(camUpLenSq)))
        {
            rawCamUp = uMainViewProj[1].xyz;
            camUpLenSq = dot(rawCamUp, rawCamUp);
        }
        if (!(camUpLenSq > 1e-8f && isfinite(camUpLenSq)))
        {
            rawCamUp = uUnjitteredViewProj[1].xyz;
            camUpLenSq = dot(rawCamUp, rawCamUp);
        }
        const float3 camUp = (camUpLenSq > 1e-8f && isfinite(camUpLenSq))
            ? (rawCamUp * rsqrt(camUpLenSq))
            : float3(0.0f, 0.0f, 1.0f);

        // Round 73: World-Z stabilized camera-ray basis matching computeStabilizedImpostorBasis()
        // 1:1 so elevated views looking down from a balcony/stage do not roll billboards sideways.
        const float blendToCamUp = smoothstep(0.85f, 0.985f, abs(fwd.z));
        const float3 rawUpRef = lerp(float3(0.0f, 0.0f, 1.0f), camUp, blendToCamUp);
        const float upRefLenSq = dot(rawUpRef, rawUpRef);
        const float3 upRef = (upRefLenSq > 1e-8f && isfinite(upRefLenSq))
            ? (rawUpRef * rsqrt(upRefLenSq))
            : camUp;

        float3 rawRight = cross(fwd, upRef);
        float rightLenSq = dot(rawRight, rawRight);
        if (!(rightLenSq > 1e-8f && isfinite(rightLenSq)))
        {
            rawRight = cross(fwd, camUp);
            rightLenSq = dot(rawRight, rawRight);
        }
        if (!(rightLenSq > 1e-8f && isfinite(rightLenSq)))
        {
            const float3 fallbackUp = (abs(fwd.z) < 0.999f) ? float3(0.0f, 0.0f, 1.0f) : float3(1.0f, 0.0f, 0.0f);
            rawRight = cross(fwd, fallbackUp);
            rightLenSq = dot(rawRight, rawRight);
        }
        billboardRight = (rightLenSq > 1e-8f) ? (rawRight * rsqrt(rightLenSq)) : float3(0.0f, 1.0f, 0.0f);
        billboardUp = cross(billboardRight, fwd);
        const float upLenSq = dot(billboardUp, billboardUp);
        billboardUp = (upLenSq > 1e-8f) ? (billboardUp * rsqrt(upLenSq)) : float3(0.0f, 0.0f, 1.0f);
    }

    // 2 CCW triangles (0,1,2) and (0,2,3): BL(-1,-1)->UV(0,1), BR(+1,-1)->UV(1,1), TR(+1,+1)->UV(1,0), TL(-1,+1)->UV(0,0)
    const uint cornerLut[6] = { 0u, 1u, 2u, 0u, 2u, 3u };
    const uint cIdx = cornerLut[min(vertexId, 5u)];
    const float2 corner = float2(
        (cIdx == 1u || cIdx == 2u) ? 1.0f : -1.0f,
        (cIdx >= 2u)               ? 1.0f : -1.0f);
    const float2 localUv = float2(
        (corner.x > 0.0f) ? 1.0f : 0.0f,
        (corner.y > 0.0f) ? 0.0f : 1.0f);

    const precise float3 offsetWS = billboardRight * (corner.x * quadHalfW) + billboardUp * (corner.y * quadHalfH);
    const precise float3 worldPos = centerCamRel + offsetWS;
    const precise float4 mainClip = mul(uUnjitteredViewProj, float4(worldPos, 1.0f));

    o.positionCS  = isShadowPass
        ? (((uPassModeAndFlags & (65536u | 131072u)) == 131072u)
            ? float4(2.0f, 2.0f, 2.0f, 1.0f)
            : mul(uActiveShadowViewProj, float4(worldPos, 1.0f)))
        : mainClip;
    o.localUv     = localUv;
    o.worldCamRel = worldPos;
    o.currClip    = mainClip;

    const precise float3 prevWorldPos = prevCenterCamRel + offsetWS;
    o.prevClip = mul(uPrevViewProjForCurrCamRel, float4(prevWorldPos, 1.0f));

    // Offset shadow receiver sample forward past the sun-facing shadow quad to prevent impostor self-shadowing
    const float shadowPush = max(0.0f, -dot(offsetWS, L_vs)) + 0.22f;
    const float3 shadowSamplePos = worldPos + L_vs * shadowPush;
    o.shadowPosCSAndPush = float4(mul((float3x4)uShadowViewProj, float4(shadowSamplePos, 1.0f)), shadowPush);

    o.tileMeta = uint4(
        inst.atlasSlot & 127u,
        selectedView,
        inst.packedFlagsAndDither,
        asuint(safeAvatarYaw));
    o.tintRGBA = inst.tintRGBA;
    return o;
}

VSAvatarImpostorOut VSAvatarImpostorMain(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
{
    return buildAvatarImpostorQuadVertex(vertexId, instanceId, false);
}

VSAvatarImpostorOut VSImpostorCardMain(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
{
    return buildAvatarImpostorQuadVertex(vertexId, instanceId, false);
}

VSAvatarImpostorOut VSAvatarImpostorShadowMain(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
{
    return buildAvatarImpostorQuadVertex(vertexId, instanceId, true);
}
)") + std::string(R"(
void sampleAvatarImpostorTileAndClip(
    VSAvatarImpostorOut input,
    bool isShadowSample,
    out float2 outAtlasUv,
    out uint outSlice,
    out int2 outTileMinPx,
    out int2 outTileMaxPx,
    out float3 outAlbedoLinear)
{
    // Main-camera loading marker. Both prepass and lit use this same
    // analytic footprint, including when no atlas descriptors are bound.
    [branch] if ((input.tileMeta.z & 8u) != 0u)
    {
        const float2 p = abs(input.localUv * 2.0f - 1.0f);
        const float edge = dot(p, float2(0.65f, 0.65f)) + 0.35f * dot(p, p);
        clip(1.0f - edge);
        outAtlasUv = 0;
        outSlice = 0u;
        outTileMinPx = outTileMaxPx = 0;
        outAlbedoLinear = lerp(float3(0.33f, 0.35f, 0.37f), float3(0.15f, 0.17f, 0.19f), saturate(edge));
        return;
    }
    // Round 121 (Alternativ B): 4096x4096x{1..16} atlas: 2x4 = 8 high-res 2048x1024 tiles per slice
    // (128 slots total). Each 2048x1024 tile holds 13 hemisphere views:
    //   0..7:  4x2 grid of 384x512 eye-level views at [0..1536) x [0..1024)
    //   8..11: 2x2 grid of 256x340 elevated (45 deg) views at [1536..2048) x [0..680)
    //   12:    1x 344x344 pure top-down zenith (90 deg) view at [1536..1880) x [680..1024)
    const uint slot     = input.tileMeta.x & 127u;
    outSlice            = (slot >> 3u) & 15u;
    const uint localIdx = slot & 7u;
    const uint col      = localIdx & 1u;
    const uint row      = (localIdx >> 1u) & 3u;
    const uint viewIdx  = min(input.tileMeta.y & 15u, 12u);

    uint cellX = 0u;
    uint cellY = 0u;
    uint cellW = 384u;
    uint cellH = 512u;
    if (viewIdx < 8u)
    {
        cellX = (viewIdx & 3u) * 384u;
        cellY = ((viewIdx >> 2u) & 1u) * 512u;
        cellW = 384u;
        cellH = 512u;
    }
    else if (viewIdx < 12u)
    {
        const uint ev = viewIdx - 8u;
        cellX = 1536u + (ev & 1u) * 256u;
        cellY = ((ev >> 1u) & 1u) * 340u;
        cellW = 256u;
        cellH = 340u;
    }
    else
    {
        cellX = 1536u;
        cellY = 680u;
        cellW = 344u;
        cellH = 344u;
    }

    outTileMinPx = int2(int(col * 2048u + cellX), int(row * 1024u + cellY));
    outTileMaxPx = outTileMinPx + int2(int(cellW) - 1, int(cellH) - 1);

    // Half-texel guard-band clamp strictly inside the active view cell guarantees 0.000% bleed
    // between adjacent hemisphere views or neighbor slots under bilinear filtering.
    const float2 cellDims = float2(float(cellW), float(cellH));
    const float2 clampedLocalPx = clamp(
        input.localUv * cellDims,
        float2(0.5f, 0.5f),
        cellDims - float2(0.5f, 0.5f));

    outAtlasUv = (float2(float(outTileMinPx.x), float(outTileMinPx.y)) + clampedLocalPx) * (1.0f / 4096.0f);

    Texture2DArray<float4> albedoAtlas = ResourceDescriptorHeap[uSrvHeapFrameBase + 8210u];
    SamplerState sClampUnbiased = SamplerDescriptorHeap[firedodoSamplerBankBase() + 8u];
    const float4 albedoSample = albedoAtlas.SampleLevel(sClampUnbiased, float3(outAtlasUv, float(outSlice)), 0.0f);

    const bool instFlagJelly = ((input.tileMeta.z & 1u) != 0u);
    const float alphaClipThreshold = isShadowSample ? 0.25f : (instFlagJelly ? 0.35f : 0.08f);
    const float effAlpha = albedoSample.a * saturate(input.tintRGBA.a);
    if (effAlpha < alphaClipThreshold)
    {
        discard;
    }

    // albedoAtlas SRV is R8G8B8A8_UNORM_SRGB (hardware-decoded linear RGB); unpremultiply in linear space
    outAlbedoLinear = saturate(albedoSample.rgb * rcp(max(albedoSample.a, 1.0f / 255.0f)));
}

void decodeAvatarImpostorNormalAndFlags(
    float2 atlasUv,
    uint slice,
    int2 tileMinPx,
    int2 tileMaxPx,
    float avatarYawRad,
    uint packedFlagsAndDither,
    out float3 outNormalWS,
    out float outRoughness,
    out bool outIsUnlitOrJellyDoll,
    out bool outIsMetallic)
{
    [branch] if ((packedFlagsAndDither & 8u) != 0u)
    {
        outNormalWS = float3(0.0f, 0.0f, 1.0f);
        outRoughness = 1.0f;
        outIsUnlitOrJellyDoll = true;
        outIsMetallic = false;
        return;
    }
    Texture2DArray<float4> normAtlas = ResourceDescriptorHeap[uSrvHeapFrameBase + 8211u];
    const float2 exactPx = atlasUv * 4096.0f;
    const int2 centerPx = clamp(int2(exactPx), tileMinPx, tileMaxPx);
    float4 nSample = normAtlas.Load(int4(centerPx, int(slice), 0));

    // On outer half of a bilinear silhouette pixel, snap to nearest populated 2x2 neighbor in 512x512 tile
    if (nSample.b < 0.01f)
    {
        const int2 baseBilin = int2(floor(exactPx - 0.5f));
        const int2 p00 = clamp(baseBilin + int2(0, 0), tileMinPx, tileMaxPx);
        const int2 p10 = clamp(baseBilin + int2(1, 0), tileMinPx, tileMaxPx);
        const int2 p01 = clamp(baseBilin + int2(0, 1), tileMinPx, tileMaxPx);
        const int2 p11 = clamp(baseBilin + int2(1, 1), tileMinPx, tileMaxPx);
        const float4 s00 = normAtlas.Load(int4(p00, int(slice), 0));
        const float4 s10 = normAtlas.Load(int4(p10, int(slice), 0));
        const float4 s01 = normAtlas.Load(int4(p01, int(slice), 0));
        const float4 s11 = normAtlas.Load(int4(p11, int(slice), 0));
        if (s00.b >= 0.01f)      nSample = s00;
        else if (s10.b >= 0.01f) nSample = s10;
        else if (s01.b >= 0.01f) nSample = s01;
        else if (s11.b >= 0.01f) nSample = s11;
    }

    const uint flags2b = (nSample.b >= 0.01f) ? uint(nSample.a * 3.0f + 0.5f) : 0u;
    outIsUnlitOrJellyDoll = ((packedFlagsAndDither & 1u) != 0u) || ((flags2b & 1u) != 0u);
    outIsMetallic         = !outIsUnlitOrJellyDoll && ((flags2b & 2u) != 0u);
    outRoughness          = (nSample.b >= 0.01f) ? clamp(nSample.b, 0.04f, 1.0f) : 0.55f;

    if (outIsUnlitOrJellyDoll || nSample.b < 0.01f)
    {
        outNormalWS = float3(0.0f, 0.0f, 1.0f);
        return;
    }

    const float3 N_local = decodeOctahedralNormal(nSample.rg);
    float sinY = 0.0f, cosY = 1.0f;
    sincos(avatarYawRad, sinY, cosY);
    outNormalWS = normalize(float3(
        N_local.x * cosY - N_local.y * sinY,
        N_local.x * sinY + N_local.y * cosY,
        N_local.z));
}

void PSAvatarImpostorShadowMain(VSAvatarImpostorOut input)
{
    float2 atlasUv;
    uint slice;
    int2 tileMinPx, tileMaxPx;
    float3 unusedSrgb;
    sampleAvatarImpostorTileAndClip(input, true, atlasUv, slice, tileMinPx, tileMaxPx, unusedSrgb);
}

PSPrepassMrtOut PSAvatarImpostorPrepassMain(VSAvatarImpostorOut input)
{
    float2 atlasUv;
    uint slice;
    int2 tileMinPx, tileMaxPx;
    float3 impAlbedoSrgb;
    sampleAvatarImpostorTileAndClip(input, false, atlasUv, slice, tileMinPx, tileMaxPx, impAlbedoSrgb);

    float3 N_ws;
    float roughness;
    bool isUnlitOrJelly;
    bool isMetallic;
    decodeAvatarImpostorNormalAndFlags(
        atlasUv, slice, tileMinPx, tileMaxPx,
        asfloat(input.tileMeta.w), input.tileMeta.z,
        N_ws, roughness, isUnlitOrJelly, isMetallic);

    float2 motionPx = float2(0.0f, 0.0f);
    if (input.currClip.w > 1e-5f && input.prevClip.w > 1e-5f)
    {
        const float2 currNdc = input.currClip.xy / input.currClip.w;
        const float2 prevNdc = input.prevClip.xy / input.prevClip.w;
        const float2 effViewport = (uViewportAndNearZ.x > 0.5f && uViewportAndNearZ.y > 0.5f)
            ? uViewportAndNearZ.xy
            : float2(1920.0f, 1080.0f);
        motionPx = (currNdc - prevNdc) * float2(0.5f, -0.5f) * effViewport;
        if (any(isnan(motionPx)) || any(isinf(motionPx)))
        {
            motionPx = float2(0.0f, 0.0f);
        }
    }

    const float3 outN = isUnlitOrJelly ? float3(0.0f, 0.0f, 1.0f) : N_ws;
    const float2 octNormal = encodeOctahedralUnorm(outN);
    PSPrepassMrtOut outMrt;
    outMrt.velocityPx  = motionPx;
    outMrt.thinGBuffer = float4(
        octNormal.x,
        octNormal.y,
        isUnlitOrJelly ? 1.0f : roughness,
        isMetallic ? 1.0f : 0.0f);
    const uint impFlags8 = 1u | 4u | (isUnlitOrJelly ? 32u : 0u) | (isMetallic ? (3u << 6u) : 0u);
    outMrt.primaryAlbedo = float4(saturate(impAlbedoSrgb), float(impFlags8) * (1.0f / 255.0f));
    return outMrt;
}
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

float4 PSAvatarImpostorMain(VSAvatarImpostorOut input) : SV_Target0
{
    float2 atlasUv;
    uint slice;
    int2 tileMinPx, tileMaxPx;
    float3 atlasLin;
    sampleAvatarImpostorTileAndClip(input, false, atlasUv, slice, tileMinPx, tileMaxPx, atlasLin);

    float3 N;
    float roughness;
    bool isUnlitOrJelly;
    bool isMetallic;
    decodeAvatarImpostorNormalAndFlags(
        atlasUv, slice, tileMinPx, tileMaxPx,
        asfloat(input.tileMeta.w), input.tileMeta.z,
        N, roughness, isUnlitOrJelly, isMetallic);

    const bool instFlagJelly = ((input.tileMeta.z & 1u) != 0u);
    float3 baseLin = atlasLin;
    if (instFlagJelly)
    {
        baseLin = any(abs(input.tintRGBA.rgb - 1.0f) > 0.004f)
            ? firedodoSrgbToLinearRgb(saturate(input.tintRGBA.rgb))
            : atlasLin;
    }
    else
    {
        baseLin = saturate(atlasLin * firedodoSrgbToLinearRgb(saturate(input.tintRGBA.rgb)));
    }

    const bool hasPunctualLights = (uPunctualAndWaveBCounts.x > 0u);
#if defined(FIREDODO_SDR_WORLD_RTV)
    const bool hasLiveA4Sky = false;
#else
    const bool hasLiveA4Sky = (uPbrSelectedLightAndClassicMode.w >= 0.0f) &&
        (uPbrScalesAndDensity.w > 0.5f) &&
        ((uPbrScalesAndDensity.x + uPbrScalesAndDensity.y) > 0.01f);
#endif
    // atlasLin is ALREADY hardware-decoded linear RGB from R8G8B8A8_UNORM_SRGB SRV (zero double-gamma!)
    const float3 albedo = baseLin;

    const float camDistSq = dot(input.worldCamRel, input.worldCamRel);
    const float invCamDist = rsqrt(max(camDistSq, 1e-8f));
    const float3 V = -input.worldCamRel * invCamDist;
    if (dot(N, V) < 0.0f)
    {
        N = -N;
    }

    const float3 specAaDndu = ddx(N);
    const float3 specAaDndv = ddy(N);

    const bool useCoherentA4Pbr = hasLiveA4Sky || (isMetallic && (uPbrSelectedLightAndClassicMode.w >= 0.0f));
    const bool a4ClassicMode = useCoherentA4Pbr && (uPbrSelectedLightAndClassicMode.w > 0.5f);

    float3 lit = float3(0.0f, 0.0f, 0.0f);
    float3 a4LinearHorizonFog = float3(0.0f, 0.0f, 0.0f);

    if (isUnlitOrJelly)
    {
        // 100% flat unlit Firestorm 7.2.5 JellyDoll (hemi = 1.0f, zero normal formShade) matching 3D JellyDoll identically
        const float hemi = 1.0f;
        lit = albedo * hemi;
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
            a4LinearHorizonFog = linAmbSky * 0.95f + linSunSky * 0.08f;
        }
    }
    else
    {
        const float preSpecAaRoughness = roughness;
        roughness = firedodoApplySpecularAA(roughness, specAaDndu, specAaDndv);
        const float specAaEnvFilter = ((uPunctualAndWaveBCounts.w & 262144u) != 0u)
            ? saturate((roughness - preSpecAaRoughness) * 2.8f)
            : 0.0f;
        const float3 L = useCoherentA4Pbr
            ? (dot(uPbrSelectedWorldLightAndLightnormY.xyz, uPbrSelectedWorldLightAndLightnormY.xyz) > 1e-12f
                  ? normalize(uPbrSelectedWorldLightAndLightnormY.xyz)
                  : uFrameSunDirAndIntensity.xyz)
            : uFrameSunDirAndIntensity.xyz;
        const float NdotL = saturate(dot(N, L));
        const float NdotV = max(dot(N, V), 1e-4f);
        const float gtaoAo = firedodoSampleScreenGtao(input.positionCS.xy);
        const float shadowVis = computeDirectionalShadowFactorCsm(
            input.worldCamRel + L * input.shadowPosCSAndPush.w,
            L * 0.025f,
            input.shadowPosCSAndPush.xyz,
            NdotL,
            0.00075f,
            input.positionCS.xy);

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
            float3 sunlit = a4Sunlight * exp(-lightAtten * aboveHorizonFactor);
            const float3 tmpAmbient = a4Ambient + (1.0f - a4Ambient) * (a4CloudShadow * 0.5f);
            float3 amblit = pow(max(tmpAmbient, 0.0f), 0.9f) * 0.57f;
            const float ambAngle = min(abs(dot(N, L)), 1.0f) * 0.5f;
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

            const float3 linAmbSky = a4ClassicMode ? (firedodoSrgbToLinearRgb(max(tmpAmbient, 0.0f)) * a4AmbScale) : amblit;
            const float3 linSunSky = a4ClassicMode
                ? (firedodoSrgbToLinearRgb(max(a4Sunlight * exp(-lightAtten * aboveHorizonFactor), 0.0f)) * (a4SunScale * uWeatherDaylightShares.z))
                : sunlit;
            a4LinearHorizonFog = linAmbSky * 0.95f + linSunSky * 0.08f;

            const float3 R_ibl = reflect(-V, N);
            const float3 linearSkyZenith = max(linAmbSky * 1.15f + max(a4BlueDensity, 0.0f) * (0.35f * a4AmbScale), linAmbSky * 0.55f);
            const float3 linearSkyHorizon = linAmbSky * 0.95f + linSunSky * (0.12f * saturate(1.0f - abs(R_ibl.z)));
            const float3 linearSkyGround = linAmbSky * 0.25f;
            float3 iblRadiance = (R_ibl.z >= 0.0f)
                ? lerp(linearSkyHorizon, linearSkyZenith, smoothstep(0.0f, 0.85f, R_ibl.z))
                : lerp(linearSkyHorizon, linearSkyGround, saturate(-R_ibl.z * 2.5f));
            if (specAaEnvFilter > 0.0f)
            {
                float3 iblPrefiltered = lerp(lerp(linearSkyGround, linearSkyZenith, 0.55f), linearSkyHorizon, 0.42f);
                iblRadiance = lerp(iblRadiance, iblPrefiltered, specAaEnvFilter * 0.82f);
            }
            const float rDotSun = saturate(dot(R_ibl, L));
            if (rDotSun > 0.0f && shadowVis > 1e-4f)
            {
                float sunGloss = saturate(1.0f - roughness);
                float sunPow = lerp(4.0f, 128.0f, sunGloss);
                float preSunPow = lerp(4.0f, 128.0f, saturate(1.0f - preSpecAaRoughness));
                float sunNorm = (specAaEnvFilter > 0.0f) ? ((sunPow + 2.0f) / max(preSunPow + 2.0f, 6.0f)) : 1.0f;
                iblRadiance += linSunSky * pow(rDotSun, sunPow) * sunNorm * (0.15f + 0.85f * sunGloss * sunGloss) * shadowVis;
            }

            const float probeAmbScale = max(0.0f, uReflectionProbeParams.w);
            const float skyHdrScale = max(abs(uEepSunColorAndIntensity.w), 0.05f);
            float3 irradiance = amblit;
)") + std::string(R"(
            if (!a4ClassicMode && probeAmbScale > 0.0f && a4DensityMult > 0.0f && (a4SunScale + a4AmbScale) > 0.0f)
            {
                const float bdMin = min(a4BlueDensity.r, min(a4BlueDensity.g, a4BlueDensity.b));
                const float bdMax = max(a4BlueDensity.r, max(a4BlueDensity.g, a4BlueDensity.b));
                const float bdL = max(0.5f * (bdMin + bdMax), 0.0f);
                const float bhL = clamp(bdL * 1.12f, 0.0f, 1.5f);
                const float combL = max(bdL + abs(a4HazeDensity), 1e-5f);
                const float bwL = bdL / combL;
                const float hwL = abs(a4HazeDensity) / combL;
                const float offAxisSky = 1.0f / max(1e-4f, 0.42f + max(0.0f, a4LightnormY));
                const float3 sunSkySrgb = max(a4Sunlight, 0.0f) * exp(-lightAtten * offAxisSky);
                const float sunSkyL = 0.5f * (min(sunSkySrgb.r, min(sunSkySrgb.g, sunSkySrgb.b)) +
                                              max(sunSkySrgb.r, max(sunSkySrgb.g, sunSkySrgb.b)));
                const float3 ambBounce = max(a4Ambient, 0.0f) * 0.35f;
                const float ambBounceL = 0.5f * (min(ambBounce.r, min(ambBounce.g, ambBounce.b)) +
                                                 max(ambBounce.r, max(ambBounce.g, ambBounce.b)));
                const float tauSky = combL * (a4DensityMult * a4MaxY / 0.42f);
                const float transSky = exp(-clamp(tauSky, 0.0f, 12.0f));
                const float hazeGlowAvg = (uEepSunColorAndIntensity.w > 0.05f) ? 0.72f : 0.0f;
                const float aboveCloudSrgb = (bhL * bwL * (sunSkyL + ambBounceL) +
                                              0.19f * hwL * (sunSkyL * hazeGlowAvg + ambBounceL)) * (1.0f - transSky);
                const float sunBelowL = sunSkyL * (1.0f - a4CloudShadow);
                const float ambBelowL = ambBounceL + max(0.0f, 1.0f - ambBounceL) * (a4CloudShadow * 0.5f);
                const float belowCloudSrgb = bhL * bwL * (sunBelowL + ambBelowL) +
                                             0.19f * hwL * (sunBelowL * hazeGlowAvg + ambBelowL);
                const float skyDomeSrgb2x = clamp(lerp(aboveCloudSrgb, belowCloudSrgb, 1.0f - sqrt(sqrt(transSky))) * 2.0f, 0.0f, 5.0f);
                const float skyDomeLinear = firedodoSrgbToLinearChannel(skyDomeSrgb2x) * skyHdrScale;

                const float3 groundBounceLin = sunlit * 0.16f + skyDomeLinear.xxx * 0.22f;
                const float hemiUp = saturate(N.z * 0.5f + 0.5f);
                const float3 probe0Irr = lerp(groundBounceLin, skyDomeLinear.xxx, 0.35f + 0.65f * hemiUp);
                irradiance = lerp(amblit, probe0Irr * probeAmbScale, min(probeAmbScale, 1.0f));

                const float3 skyZenLin = firedodoSrgbToLinearRgb(clamp(uEepSkyZenithAndMoon.xyz, 0.0f, 5.0f)) * skyHdrScale;
                const float3 skyHorLin = firedodoSrgbToLinearRgb(clamp(uEepSkyHorizonAndHaze.xyz, 0.0f, 5.0f)) * skyHdrScale;
                a4LinearHorizonFog = skyHorLin;
                float3 skyRefl = (R_ibl.z >= 0.0f)
                    ? lerp(skyHorLin, skyZenLin, pow(saturate(R_ibl.z), 0.55f))
                    : lerp(skyHorLin, groundBounceLin, saturate(-R_ibl.z * 2.5f));
                if (specAaEnvFilter > 0.0f)
                {
                    float3 skyPrefiltered = lerp(lerp(groundBounceLin, skyZenLin, 0.55f), skyHorLin, 0.42f);
                    skyRefl = lerp(skyRefl, skyPrefiltered, specAaEnvFilter * 0.82f);
                }
                if (rDotSun > 0.0f && shadowVis > 1e-4f)
                {
                    float sunGloss = saturate(1.0f - roughness);
                    float sunPow = lerp(4.0f, 128.0f, sunGloss);
                    float preSunPow = lerp(4.0f, 128.0f, saturate(1.0f - preSpecAaRoughness));
                    float sunNorm = (specAaEnvFilter > 0.0f) ? ((sunPow + 2.0f) / max(preSunPow + 2.0f, 6.0f)) : 1.0f;
                    skyRefl += sunlit * pow(rDotSun, sunPow) * sunNorm * (0.15f + 0.85f * sunGloss * sunGloss) * shadowVis;
                }
                iblRadiance = lerp(iblRadiance, skyRefl, min(probeAmbScale, 1.0f));
            }

            // The same light under the clouds of the weather as on the avatars nearby (shadeLitMeshCommonWithGlow)
            float deck = 0.0f;
            float underRoof = 0.0f;
            float3 deckLight = float3(0.0f, 0.0f, 0.0f);
            if (uWeatherDaylight.w > 1e-3f)
            {
                const float2 skyAndRoof = firedodoEvalSkyAndRoof(input.worldCamRel + uFrameCameraOriginAndTime.xyz, N * 0.35f, false);
                deck = uWeatherDaylight.w * skyAndRoof.x;
                underRoof = uWeatherDaylight.w * skyAndRoof.y;
                const float roofed = firedodoLightUnderRoof(underRoof, uFrameCameraOriginAndTime.xyz);
                irradiance *= a4ClassicMode ? pow(lerp(1.0f - 0.5f * underRoof, roofed, 0.5f), 1.0f / 2.2f) : roofed;
                deckLight = firedodoOvercastLight(N.z);
                const float rough = smoothstep(0.28f, 0.72f, roughness) * 0.85f;
                iblRadiance = lerp(iblRadiance, lerp(firedodoOvercastSky(R_ibl), deckLight, rough), deck);
                a4LinearHorizonFog = lerp(a4LinearHorizonFog, uWeatherDaylight.rgb * 0.5f, uWeatherDaylight.w);
            }

            if (isBindlessCapturedIblActive() && uReflectionProbePosRadius.w > 0.0f &&
                isfinite(uReflectionProbePosRadius.w) &&
                (uReflectionProbeParams.z > 0.5f || (!a4ClassicMode && uReflectionProbeParams.y > 0.5f)))
            {
                const float3 probeOffset = (input.worldCamRel - uReflectionProbePosRadius.xyz) / uReflectionProbePosRadius.w;
                const float probeOffsetSq = dot(probeOffset, probeOffset);
                if (probeOffsetSq < 1.0f)
                {
                    const float probeWeight = 1.0f - smoothstep(0.64f, 1.0f, probeOffsetSq);
                    const float reflLenSq = dot(R_ibl, R_ibl);
                    if (uReflectionProbeParams.z > 0.5f && reflLenSq > 1e-8f && isfinite(reflLenSq))
                    {
                        const float3 ray = R_ibl * rsqrt(reflLenSq);
                        const float projected = dot(probeOffset, ray);
                        const float sphereExit = sqrt(max(0.0f, projected * projected + 1.0f - probeOffsetSq)) - projected;
                        const float3 probeDir = probeOffset + sphereExit * ray;
                        const float probeLod = roughness * max(0.0f, uReflectionProbeParams.x);
                        const float3 capturedRad = max(0.0f, firedodoSampleReflProbeCubeLevel(probeDir, probeLod).rgb);
                        iblRadiance = lerp(iblRadiance, capturedRad, probeWeight);
                    }
                    if (!a4ClassicMode && uReflectionProbeParams.y > 0.5f)
                    {
                        const float projN = dot(probeOffset, N);
                        const float exitN = sqrt(max(0.0f, projN * projN + 1.0f - probeOffsetSq)) - projN;
                        const float3 probeNormDir = probeOffset + exitN * N;
                        const float3 capturedIrr = max(0.0f, firedodoSampleIrrProbeCubeLevel(probeNormDir, 0.0f).rgb) * probeAmbScale;
                        const float3 targetIrr = lerp(amblit, capturedIrr, min(probeAmbScale, 1.0f));
                        const float3 takenAt = uReflectionProbePosRadius.xyz + uFrameCameraOriginAndTime.xyz;
                        irradiance = lerp(irradiance, targetIrr * firedodoLightUnderRoof(underRoof, takenAt), probeWeight);
                    }
                }
            }
            if (min(uPunctualAndWaveBCounts.z, 16u) > 0u)
            {
                firedodoEvaluateBindlessMultiProbes(
                    input.worldCamRel,
                    R_ibl,
                    N,
                    roughness,
                    probeAmbScale,
                    !a4ClassicMode,
                    amblit,
                    underRoof,
                    iblRadiance,
                    irradiance);
            }
            if (deck > 0.0f)
            {
                irradiance = lerp(irradiance,
                    a4ClassicMode ? (firedodoLinearToSrgbRgb(deckLight * (1.0f / 1.1f)) * (1.0f / 0.9f)) : deckLight, deck);
            }
)") + std::string(R"(
            if (isMetallic)
            {
                const float nv = clamp(abs(dot(N, V)), 0.001f, 1.0f);
                const float3 dc = float3(0.0f, 0.0f, 0.0f);
                const float3 sc = albedo;
                const float2 brdfSplit = isBindlessCapturedIblActive()
                    ? firedodoSampleBrdfLutLevel(float2(nv, 1.0f - roughness))
                    : float2(1.0f - roughness * 0.25f, pow(1.0f - nv, 5.0f) * (1.0f - roughness));
                const float gtaoSpecOcc = computeSpecularAO(nv, gtaoAo, roughness, uPunctualAndWaveBCounts.w);
                const float3 iblSpec = iblRadiance * (sc * brdfSplit.x + brdfSplit.y) * gtaoSpecOcc;
                float nlPunctual = 0.001f;
                float3 diffPunctual = float3(0.0f, 0.0f, 0.0f);
                float3 specPunctual = float3(0.0f, 0.0f, 0.0f);
                firedodoPbrPunctual(dc, sc, roughness, N, V, L, nlPunctual, diffPunctual, specPunctual);
                lit = max(0.0f, iblSpec + clamp(nlPunctual * specPunctual, 0.0f, 10.0f) * sunlit * 3.0f * shadowVis);
            }
            else
            {
                const float nv = clamp(abs(dot(N, V)), 0.001f, 1.0f);
                const float2 brdfSplitDiel = isBindlessCapturedIblActive()
                    ? firedodoSampleBrdfLutLevel(float2(nv, 1.0f - roughness))
                    : float2(1.0f - roughness * 0.25f, pow(1.0f - nv, 5.0f) * (1.0f - roughness));
                const float gtaoSpecOccDiel = computeSpecularAO(nv, gtaoAo, roughness, uPunctualAndWaveBCounts.w);
                const float3 dielSpecScale = float3(0.04f, 0.04f, 0.04f) * brdfSplitDiel.x + brdfSplitDiel.y;
                const float dielEnvOcc = gtaoSpecOccDiel * (a4ClassicMode ? lerp(0.35f, 0.85f, shadowVis) : lerp(0.50f, 1.0f, shadowVis));
                const float3 dielIblSpec = iblRadiance * dielSpecScale * dielEnvOcc;
                const float3 kD_diel = saturate(1.0f - dielSpecScale);

                const float legacyGloss = saturate(1.0f - roughness);
                float3 bpDiffuse;
                if (a4ClassicMode)
                {
                    const float3 clsAmb = firedodoSrgbToLinearRgb(irradiance * 0.9f) * gtaoAo;
                    const float3 clsSun = firedodoSrgbToLinearRgb(sunlit * (NdotL * shadowVis * 0.72f));
                    bpDiffuse = firedodoSrgbToLinearRgb(
                        firedodoLinearToSrgbRgb(clsAmb) + firedodoLinearToSrgbRgb(clsSun) * 1.1f) * (albedo * kD_diel);
                }
                else
                {
                    bpDiffuse = (albedo * kD_diel) * (irradiance * gtaoAo + sunlit * (NdotL * shadowVis * 0.92f));
                }
                float3 bpSpec = float3(0.0f, 0.0f, 0.0f);
                if (legacyGloss > 1e-4f && NdotL > 0.0f && shadowVis > 1e-4f)
                {
                    const float3 H_bp = normalize(L + V);
                    const float NdotH_bp = saturate(dot(N, H_bp));
                    if (NdotH_bp > 1e-4f)
                    {
                        const float specPow = exp2(7.5f * legacyGloss + 1.0f);
                        const float3 sunSpecCol = a4ClassicMode ? firedodoSrgbToLinearRgb(max(sunlit, 0.0f)) : sunlit;
                        bpSpec = ((specPow + 2.0f) * 0.025f * legacyGloss) * pow(NdotH_bp, specPow) * (NdotL * shadowVis) * sunSpecCol;
                    }
                }
                lit = max(0.0f, bpDiffuse + bpSpec + dielIblSpec);
            }
        }
        else
        {
            const float hemi = saturate(N.z * 0.5f + 0.5f);
            const float3 skyAmbient = firedodoSrgbToLinearRgb(max(uEepAmbientColorAndProbeAmb.xyz, 0.0f));
            const float3 groundAmbient = skyAmbient * float3(0.82f, 0.79f, 0.75f);
            const float3 skyAmb = lerp(groundAmbient, skyAmbient, hemi) * gtaoAo;
            const float3 sunColor = firedodoSrgbToLinearRgb(max(uEepSunColorAndIntensity.xyz, 0.0f)) * shadowVis;
            const float legacyGloss = saturate(1.0f - roughness);
            float3 spec = float3(0.0f, 0.0f, 0.0f);
            if (NdotL > 0.0f && legacyGloss > 1e-4f)
            {
                const float3 H = normalize(L + V);
                const float NdotH = saturate(dot(N, H));
                if (NdotH > 1e-4f)
                {
                    const float specPower = exp2(7.5f * legacyGloss + 1.0f);
                    const float fTerm = (0.04f + 0.22f * legacyGloss) * (0.35f + 0.65f * pow(saturate(1.0f - NdotV), 5.0f));
                    spec = fTerm * ((specPower + 2.0f) * (0.045f * legacyGloss)) * pow(NdotH, specPower) * NdotL * sunColor;
                }
            }
            lit = albedo * (skyAmb + sunColor * NdotL) + spec;
        }

        if (hasPunctualLights)
        {
            const float3 punctualHdr = firedodoEvaluateBindlessPunctualLights(
                input.worldCamRel,
                N,
                V,
                albedo,
                float3(1.0f, 1.0f, 1.0f),
                roughness,
                isMetallic ? 1.0f : 0.0f,
                isMetallic,
                false);
            lit += punctualHdr;
        }
    }

    if (!isUnlitOrJelly && useCoherentA4Pbr && a4ClassicMode)
    {
        lit *= 1.1f;
    }

    // Exact stock OpenGL waterFogF.glsl + waterHazeF.glsl underwater fog & distant air haze matching 3D avatars
    const float camWorldZ = uFrameCameraOriginAndTime.z;
    const float3 fragWorldPos = input.worldCamRel + uFrameCameraOriginAndTime.xyz;
    const float fragWorldZ = fragWorldPos.z;
    const float waterHeightZ = resolveImpostorWaterHeightAtWorldXY(fragWorldPos.xy);
    const bool camInDryExcl = isCameraInWaterExclusion();
    const bool allowSubmergedFragFog = ((uPunctualAndWaveBCounts.w & 2u) == 0u) && ((uPassModeAndFlags & 16384u) == 0u);
    float3 uwFogLin = float3(0.0f, 0.0f, 0.0f);
    float uwKd = 0.0f, uwKdAbove = 0.0f, uwKs = 0.0f, uwE0 = 0.0f;
    bool camUnderwater = false;
    resolveImpostorStockWaterFogParams(uwFogLin, uwKd, uwKdAbove, uwKs, uwE0, camUnderwater);
    camUnderwater = camUnderwater && !camInDryExcl;
    const bool applyUwHere = !camInDryExcl && !instFlagJelly &&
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
        lit = applyImpostorStockWaterFogStepLinear(max(lit, 0.0f), waterPathLen, rayDirZ, uwFogLin, activeKd, uwKs, activeE0, true);
    }
    else if (!camUnderwater && !instFlagJelly && camDistSq > 25600.0f && (!isUnlitOrJelly || !useCoherentA4Pbr || a4ClassicMode))
    {
        const float fogDist = (camDistSq * invCamDist) - 160.0f;
        const float fogFactor = saturate(1.0f - exp(-fogDist * 0.0020f * clamp(uEepSkyHorizonAndHaze.w, 0.25f, 2.5f)));
        const float3 hazeRgb = useCoherentA4Pbr
            ? a4LinearHorizonFog
            : firedodoSrgbToLinearRgb(saturate(uEepSkyHorizonAndHaze.xyz));
        lit = lerp(lit, hazeRgb, fogFactor * 0.14f);
    }

#if defined(FIREDODO_HDR_WORLD_RTV)
    return float4(firedodoSanitizeHdrRgb(lit), 0.0f);
#elif defined(FIREDODO_PBR_SDR_COLOR) && defined(FIREDODO_SDR_WORLD_RTV)
    return float4(saturate(lit), 1.0f);
#else
    return float4(firedodoLinearToSrgbRgb(lit), 1.0f);
#endif
}
)");
    return kAvatarImpostorAtlasHlsl.c_str();
}
