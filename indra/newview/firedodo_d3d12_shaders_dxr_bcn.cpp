// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_shaders_dxr_bcn.cpp
 * @brief Embedded HLSL shader sources for DXR raytracing, denoise, HDR reflection composite, and GPU BCn compression (M1 split)
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_dxr_air_light_internal.h"

const char* firedodoGetBindlessDxrRaytracingHlsl() noexcept
{
    static const std::string kBindlessDxrRaytracingHlsl = std::string(R"(
#if defined(FIREDODO_DXR_ENABLE_OMM) && (FIREDODO_DXR_ENABLE_OMM != 0)
#define FIREDODO_RAYQUERY RayQuery<RAY_FLAG_NONE, RAYQUERY_FLAG_ALLOW_OPACITY_MICROMAPS>
#define FIREDODO_RAY_FLAG_SEC_OMM RAY_FLAG_FORCE_OMM_2_STATE
#else
#define FIREDODO_RAYQUERY RayQuery<RAY_FLAG_NONE>
#define FIREDODO_RAY_FLAG_SEC_OMM RAY_FLAG_NONE
#endif

cbuffer DxrBindlessPushCB : register(b0, space0)
{
    uint uSrvHeapFrameBase;
    uint uReflUavSlot;
    uint uShadowUavSlot;
    uint uDepthSrvSlot;
    uint uThinGBufSrvSlot;
    uint uInstanceCount;
    uint uViewportWidth;
    uint uViewportHeight;
};

cbuffer DxrBindlessFrameCB : register(b1, space0)
{
    row_major float4x4 uDxrInvViewProj;
    float4 uDxrSunDirAndMaxDist;
    float4 uDxrCameraOriginAndRoughCut;
    uint4  uDxrGeomCounts;
    uint4  uDxrFlags;
    float4 uDxrIndirectParams;
    float4 uDxrWaterParams;
    float4 uDxrWaterFogColor;
    float4 uDxrRestirParams0;
    uint4  uDxrRestirSlotChangedMask;
    float4 uDxrMultiBounceParams;
    uint4  uDxrRadCacheParams;
    float4 uDxrSoftShadowParams;
    // Extended 256B block for 512-light clustered DXR & ReSTIR DI:
    row_major float4x4 uDxrViewProj;
    uint4  uDxrRestirSlotChangedMask1;
    uint4  uDxrRestirSlotChangedMask2;
    uint4  uDxrRestirSlotChangedMask3;
    uint4  uDxrClusterAndExtraSlots; // x=restirTop4SrvSlot, y=restirTop4UavSlot, z=maxPunctualLights, w=maxPerCluster
    float4 uDxrSkyAmbientAndMode;    // xyz=linear raster-parity EEP amblit, w=classicMode (1.0/0.0)
    float4 uDxrSkyTintAndValid;      // xyz=linear EEP sky horizon/zenith tint, w=1.0 when sky ambient valid
    float4 uDxrSkinLook;             // x=light scattering in skin, y=shine of bare skin, z=light through leaves (0 = off)
    float4 uDxrHitLight;             // x=how strongly self-lit surfaces shine, y=smallest share of the sky light, z=room light, w=enough for it
    float4 uDxrAirOldRow[3];         // view of the old air light grid: clip x, y, w
    float4 uDxrAirLight;             // x=old grid usable, y=its SRV slot, z=UAV slot of the new one, w=ReSTIR GI slot base (0=off)
};

// Unpack bindless logical SRV base for SkyDome + Dynamic Flexi VB/IB (3 consecutive slots, 0=legacy fallback).
uint dxrSkyAndDynamicSlotBase() { return (uDxrRadCacheParams.z >> 16u) & 0xFFFFu; }

// Unpack Q8 look intensities [0..2] from unused upper bytes of uDxrFlags.y
// (bit 0 = addCamOriginFlag, bit 1 = sharp skin shadow ray bias/body shadow, bit 2 = sharp skin penumbra blur when SSSS runs).
bool  dxrSkinSharpShadowFloorActive() { return ((uDxrFlags.y & 2u) != 0u); }
bool  dxrSkinSharpShadowBlurActive()  { return ((uDxrFlags.y & 4u) != 0u); }
float dxrHairAnisoStrength() { return float((uDxrFlags.y >> 8u)  & 0xFFu) * (2.0f / 255.0f); }
float dxrSkinSheenStrength() { return float((uDxrFlags.y >> 16u) & 0xFFu) * (2.0f / 255.0f); }
float dxrSkinTransStrength() { return float((uDxrFlags.y >> 24u) & 0xFFu) * (2.0f / 255.0f); }
)") + std::string(R"(
struct FiredodoGpuInstanceMetaV1
{
    uint   vbArenaKind;
    uint   firstIndex;
    int    baseVertex;
    uint   baseColorHeapIdx;
    uint   normalHeapIdx;
    uint   ormHeapIdx;
    uint   materialFlags;
    uint   samplerHeapIdx;
    float4 baseColor;
    float4 uvScaleAndCutoff;
};

struct DxrGpuPunctualLight
{
    float4 posCamRelAndRadius;
    float4 colorLinearAndFalloff;
    float4 spotDirAndCosCutoff;
    float4 projParams;
    row_major float4x4 worldCamRelToProjUvClip;
};

struct DxrGpuEmissiveLight
{
    float4 posCamRelAndRadius;
    float4 colorAndClearance;
    uint4  texSlotAndFlags;
    uint4  geomSpan;
};

struct FiredodoGpuDrawTexMatrix2x3
{
    float4 rowU;
    float4 rowV;
};

float2 applyDxrInstanceTexUv(FiredodoGpuInstanceMetaV1 meta, float2 rawUv)
{
    float2 uv = rawUv;
    if ((meta.normalHeapIdx & 0x80000000u) != 0u)
    {
        const uint tmCount = (uDxrFlags.z >> 16u) & 0xFFFFu;
        const uint tmIdx = (meta.normalHeapIdx >> 16u) & 0x3FFFu;
        if (tmIdx < tmCount)
        {
            StructuredBuffer<FiredodoGpuDrawTexMatrix2x3> tmBuf = ResourceDescriptorHeap[uSrvHeapFrameBase + 8229u];
            const FiredodoGpuDrawTexMatrix2x3 tm = tmBuf[tmIdx];
            uv = float2(dot(uv, tm.rowU.xy) + tm.rowU.z, dot(uv, tm.rowV.xy) + tm.rowV.z);
        }
    }
    if ((meta.materialFlags & 2048u) != 0u)
    {
        const float2 uvScale = (abs(meta.uvScaleAndCutoff.x) + abs(meta.uvScaleAndCutoff.y) > 1e-8f)
            ? meta.uvScaleAndCutoff.xy
            : float2(1.0f, 1.0f);
        uv *= uvScale;
    }
    return uv;
}

RaytracingAccelerationStructure             gSceneTlas    : register(t0, space1);
StructuredBuffer<FiredodoGpuInstanceMetaV1> gInstanceMeta : register(t1, space1);
ByteAddressBuffer                           gStaticVb     : register(t2, space1);
ByteAddressBuffer                           gStaticIb     : register(t3, space1);
ByteAddressBuffer                           gSkinnedVb    : register(t4, space1);
ByteAddressBuffer                           gRiggedIb     : register(t5, space1);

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

float4 unpackRgba8Unorm(uint packed)
{
    return float4(
        float(packed & 0xFFu),
        float((packed >> 8u) & 0xFFu),
        float((packed >> 16u) & 0xFFu),
        float((packed >> 24u) & 0xFFu)) * (1.0f / 255.0f);
}

struct DxrVertexAttr
{
    float3 pos;
    float3 normal;
    float2 uv;
    float4 color;
};

DxrVertexAttr loadDxrVertex(uint arenaKind, uint vertIdx)
{
    DxrVertexAttr v;
    v.pos = float3(0.0f, 0.0f, 0.0f);
    v.normal = float3(0.0f, 0.0f, 1.0f);
    v.uv = float2(0.0f, 0.0f);
    v.color = float4(1.0f, 1.0f, 1.0f, 1.0f);

    if (arenaKind == 0u)
    {
        const uint maxVerts = (uDxrGeomCounts.x != 0u) ? uDxrGeomCounts.x : 24u;
        if (vertIdx < maxVerts)
        {
            const uint off = vertIdx * 32u;
            v.pos = asfloat(gStaticVb.Load3(off + 0u));
            v.normal = asfloat(gStaticVb.Load3(off + 12u));
            v.uv = asfloat(gStaticVb.Load2(off + 24u));
        }
    }
    else if (arenaKind == 1u)
    {
        if (vertIdx < uDxrGeomCounts.x)
        {
            const uint off = vertIdx * 36u;
            v.pos = asfloat(gStaticVb.Load3(off + 0u));
            v.normal = asfloat(gStaticVb.Load3(off + 12u));
            v.uv = asfloat(gStaticVb.Load2(off + 24u));
            v.color = unpackRgba8Unorm(gStaticVb.Load(off + 32u));
        }
    }
    else if (arenaKind == 3u)
    {
        const uint skyDynBase = dxrSkyAndDynamicSlotBase();
        if (skyDynBase > 0u)
        {
            StructuredBuffer<float4> skyDynExt = ResourceDescriptorHeap[uSrvHeapFrameBase + skyDynBase];
            const uint maxDynVerts = asuint(skyDynExt[5].x);
            if (vertIdx < maxDynVerts)
            {
                ByteAddressBuffer dynVb = ResourceDescriptorHeap[uSrvHeapFrameBase + skyDynBase + 1u];
                const uint off = vertIdx * 36u;
                v.pos = asfloat(dynVb.Load3(off + 0u));
                v.normal = asfloat(dynVb.Load3(off + 12u));
                v.uv = asfloat(dynVb.Load2(off + 24u));
                v.color = unpackRgba8Unorm(dynVb.Load(off + 32u));
            }
        }
    }
    else
    {
        if (vertIdx < uDxrGeomCounts.z)
        {
            const uint off = vertIdx * 36u;
            v.pos = asfloat(gSkinnedVb.Load3(off + 0u));
            v.normal = asfloat(gSkinnedVb.Load3(off + 12u));
            v.uv = asfloat(gSkinnedVb.Load2(off + 24u));
            v.color = unpackRgba8Unorm(gSkinnedVb.Load(off + 32u));
        }
    }
    return v;
}

uint3 loadDxrTriangleIndices(FiredodoGpuInstanceMetaV1 meta, uint primIdx)
{
    if (meta.firstIndex == 0xFFFFFFFFu)
    {
        const uint baseVert = uint(max(meta.baseVertex, 0)) + primIdx * 3u;
        return uint3(baseVert + 0u, baseVert + 1u, baseVert + 2u);
    }

    const uint idxBase = meta.firstIndex + primIdx * 3u;
    if (meta.vbArenaKind == 3u)
    {
        const uint skyDynBase = dxrSkyAndDynamicSlotBase();
        if (skyDynBase > 0u)
        {
            StructuredBuffer<float4> skyDynExt = ResourceDescriptorHeap[uSrvHeapFrameBase + skyDynBase];
            const uint maxDynIdx = asuint(skyDynExt[5].y);
            if ((idxBase + 2u) < maxDynIdx)
            {
                ByteAddressBuffer dynIb = ResourceDescriptorHeap[uSrvHeapFrameBase + skyDynBase + 2u];
                const int i0 = int(dynIb.Load((idxBase + 0u) * 4u)) + meta.baseVertex;
                const int i1 = int(dynIb.Load((idxBase + 1u) * 4u)) + meta.baseVertex;
                const int i2 = int(dynIb.Load((idxBase + 2u) * 4u)) + meta.baseVertex;
                return uint3(uint(max(i0, 0)), uint(max(i1, 0)), uint(max(i2, 0)));
            }
        }
    }
    else if (meta.vbArenaKind == 2u)
    {
        if ((idxBase + 2u) < uDxrGeomCounts.w)
        {
            const int i0 = int(gRiggedIb.Load((idxBase + 0u) * 4u)) + meta.baseVertex;
            const int i1 = int(gRiggedIb.Load((idxBase + 1u) * 4u)) + meta.baseVertex;
            const int i2 = int(gRiggedIb.Load((idxBase + 2u) * 4u)) + meta.baseVertex;
            return uint3(uint(max(i0, 0)), uint(max(i1, 0)), uint(max(i2, 0)));
        }
    }
    else
    {
        const uint maxIdx = (meta.vbArenaKind == 0u && uDxrGeomCounts.y == 0u) ? 36u : uDxrGeomCounts.y;
        if ((idxBase + 2u) < maxIdx)
        {
            const int i0 = int(gStaticIb.Load((idxBase + 0u) * 4u)) + meta.baseVertex;
            const int i1 = int(gStaticIb.Load((idxBase + 1u) * 4u)) + meta.baseVertex;
            const int i2 = int(gStaticIb.Load((idxBase + 2u) * 4u)) + meta.baseVertex;
            return uint3(uint(max(i0, 0)), uint(max(i1, 0)), uint(max(i2, 0)));
        }
    }

    const uint fallbackBase = uint(max(meta.baseVertex, 0)) + primIdx * 3u;
    return uint3(fallbackBase + 0u, fallbackBase + 1u, fallbackBase + 2u);
}

float dxrSrgbToLinearChannel(float c)
{
    return (c <= 0.04045f) ? (c * (1.0f / 12.92f)) : pow(max((c + 0.055f) * (1.0f / 1.055f), 0.0f), 2.4f);
}

float3 dxrSrgbToLinearRgb(float3 c)
{
    return float3(
        dxrSrgbToLinearChannel(saturate(c.r)),
        dxrSrgbToLinearChannel(saturate(c.g)),
        dxrSrgbToLinearChannel(saturate(c.b)));
}

uint resolveDxrHitMetaIndex(uint instId, uint primIdx)
{
    if (instId >= uInstanceCount)
    {
        return instId;
    }
    const FiredodoGpuInstanceMetaV1 rawMeta = gInstanceMeta[instId];
    if ((rawMeta.materialFlags & 16777216u) == 0u || rawMeta.ormHeapIdx == 0u)
    {
        return instId;
    }
    const uint3 tri = loadDxrTriangleIndices(rawMeta, primIdx);
    const uint packedMat = (tri.x < uDxrGeomCounts.z) ? gSkinnedVb.Load(tri.x * 36u + 32u) : 0u;
    const uint matOff = min(packedMat & 0xFFFFu, rawMeta.ormHeapIdx - 1u);
    return rawMeta.baseColorHeapIdx + matOff;
}
)") + std::string(R"(
float4 sampleDxrHitAlbedoAndNormal(
    uint instId,
    uint primIdx,
    float2 barycentrics,
    float3x4 objToWorld,
    float sampleMipLod,
    out float3 outWorldNormal,
    out float outRoughness,
    out float outOrmMetalScale,
    out float3 outEmissiveTexRgb,
    bool wantNormalMap = true,
    bool wantOrmOnlyIfMetallic = false)
{
    outWorldNormal = float3(0.0f, 0.0f, 1.0f);
    outRoughness = 0.5f;
    outOrmMetalScale = 1.0f;
    outEmissiveTexRgb = float3(1.0f, 1.0f, 1.0f);
    if (instId >= uInstanceCount)
    {
        return float4(0.75f, 0.75f, 0.75f, 1.0f);
    }

    const FiredodoGpuInstanceMetaV1 rawMeta = gInstanceMeta[instId];
    const uint3 tri = loadDxrTriangleIndices(rawMeta, primIdx);
    const bool isProxyPerVertMat = ((rawMeta.materialFlags & 16777216u) != 0u) && (rawMeta.ormHeapIdx > 0u);
    uint resolvedMetaIdx = instId;
    FiredodoGpuInstanceMetaV1 meta = rawMeta;
    if (isProxyPerVertMat)
    {
        const uint packedMat = (tri.x < uDxrGeomCounts.z) ? gSkinnedVb.Load(tri.x * 36u + 32u) : 0u;
        const uint matOff = min(packedMat & 0xFFFFu, rawMeta.ormHeapIdx - 1u);
        resolvedMetaIdx = rawMeta.baseColorHeapIdx + matOff;
        meta = gInstanceMeta[resolvedMetaIdx];
    }
    const DxrVertexAttr v0 = loadDxrVertex(rawMeta.vbArenaKind, tri.x);
    const DxrVertexAttr v1 = loadDxrVertex(rawMeta.vbArenaKind, tri.y);
    const DxrVertexAttr v2 = loadDxrVertex(rawMeta.vbArenaKind, tri.z);

    const float w1 = barycentrics.x;
    const float w2 = barycentrics.y;
    const float w0 = 1.0f - w1 - w2;

    float2 hitUv = applyDxrInstanceTexUv(meta, v0.uv * w0 + v1.uv * w1 + v2.uv * w2);

    const float4 vertCol = isProxyPerVertMat
        ? float4(1.0f, 1.0f, 1.0f, 1.0f)
        : (v0.color * w0 + v1.color * w1 + v2.color * w2);
    const float3 objN = v0.normal * w0 + v1.normal * w1 + v2.normal * w2;
    const float3 wN = float3(
        dot(objToWorld[0].xyz, objN),
        dot(objToWorld[1].xyz, objN),
        dot(objToWorld[2].xyz, objN));
    const float wNLenSq = dot(wN, wN);
    outWorldNormal = (wNLenSq > 1e-10f && isfinite(wNLenSq)) ? (wN * rsqrt(wNLenSq)) : float3(0.0f, 0.0f, 1.0f);

    const uint dxrSamplerBankBase = min(uSrvHeapFrameBase >> 15u, 2u) * 16u;
    Texture2D<float4> albedoTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(meta.baseColorHeapIdx, 32767u))];
    SamplerState samp = SamplerDescriptorHeap[NonUniformResourceIndex(dxrSamplerBankBase + (meta.samplerHeapIdx & 7u))];
    const float safeMipLod = clamp(sampleMipLod, 0.0f, 6.0f);
    const float4 texCol = albedoTex.SampleLevel(samp, hitUv, safeMipLod);

    // Wildfire R153 (PT Steg 1B): Analytic per-triangle world tangent/bitangent frame + normal map perturbation
    // on DXR reflection hits (handles both BC5 2-channel and RGB normal maps via .xy * 2 - 1 + sqrt Z).
    // Lambertian diffuse GI bounces pass wantNormalMap=false to skip tangent math + random normal-map fetches.
    if (wantNormalMap && (meta.samplerHeapIdx & 0x80000000u) != 0u)
    {
        const uint normSlot = meta.normalHeapIdx & 0xFFFFu;
        if (normSlot >= 6u && normSlot < 32768u)
        {
            const float3 e1Obj = v1.pos - v0.pos;
            const float3 e2Obj = v2.pos - v0.pos;
            const float2 uv0 = applyDxrInstanceTexUv(meta, v0.uv);
            const float2 uv1 = applyDxrInstanceTexUv(meta, v1.uv);
            const float2 uv2 = applyDxrInstanceTexUv(meta, v2.uv);
            const float2 dUv1 = uv1 - uv0;
            const float2 dUv2 = uv2 - uv0;
            const float det = dUv1.x * dUv2.y - dUv2.x * dUv1.y;
            if (abs(det) > 1e-10f)
            {
                const float invDet = rcp(det);
                const float3 tObj = (e1Obj * dUv2.y - e2Obj * dUv1.y) * invDet;
                const float3 bObj = (e2Obj * dUv1.x - e1Obj * dUv2.x) * invDet;
                float3 tW = float3(
                    dot(objToWorld[0].xyz, tObj),
                    dot(objToWorld[1].xyz, tObj),
                    dot(objToWorld[2].xyz, tObj));
                const float3 bW = float3(
                    dot(objToWorld[0].xyz, bObj),
                    dot(objToWorld[1].xyz, bObj),
                    dot(objToWorld[2].xyz, bObj));
                tW = tW - outWorldNormal * dot(tW, outWorldNormal);
                const float tLenSq = dot(tW, tW);
                if (tLenSq > 1e-10f && isfinite(tLenSq))
                {
                    tW *= rsqrt(tLenSq);
                    const float handedness = (dot(cross(outWorldNormal, tW), bW) < 0.0f) ? -1.0f : 1.0f;
                    const float3 bOrtho = cross(outWorldNormal, tW) * handedness;
                    Texture2D<float4> normTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + normSlot)];
                    const float2 nXY = normTex.SampleLevel(samp, hitUv, safeMipLod).xy * 2.0f - 1.0f;
                    const float nXY2 = dot(nXY, nXY);
                    if (nXY2 > 1e-5f)
                    {
                        const float nZ = sqrt(saturate(1.0f - nXY2));
                        const float3 pertN = tW * nXY.x + bOrtho * nXY.y + outWorldNormal * max(nZ, 0.25f);
                        const float pLenSq = dot(pertN, pertN);
                        if (pLenSq > 1e-10f && isfinite(pLenSq))
                        {
                            outWorldNormal = pertN * rsqrt(pLenSq);
                        }
                    }
                }
            }
        }
    }

    outRoughness = (meta.uvScaleAndCutoff.w > 0.0f) ? saturate(meta.uvScaleAndCutoff.w) : 0.45f;
    if ((meta.materialFlags & 32u) != 0u)
    {
        if (meta.ormHeapIdx != 0u)
        {
            bool needOrmFetch = true;
            if (wantOrmOnlyIfMetallic && (uDxrFlags.z & 1u) != 0u)
            {
                StructuredBuffer<float4> gOrmExtras = ResourceDescriptorHeap[uSrvHeapFrameBase + 8231u];
                needOrmFetch = (gOrmExtras[resolvedMetaIdx].w > 1e-4f);
                if (!needOrmFetch)
                {
                    outOrmMetalScale = 0.0f;
                }
            }
            if (needOrmFetch)
            {
                Texture2D<float4> ormTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(meta.ormHeapIdx, 32767u))];
                const float4 ormVal = ormTex.SampleLevel(samp, hitUv, safeMipLod);
                outRoughness = saturate(outRoughness * ormVal.g);
                outOrmMetalScale = saturate(ormVal.b);
            }
        }
        else if ((meta.materialFlags & 4096u) != 0u)
        {
            outRoughness = clamp(outRoughness, 0.08f, 0.85f);
            outOrmMetalScale = 0.0f;
        }
    }

    // Match Stock SL pbropaqueF.glsl:72 & Lit/Prepass Mask: always include vertex color alpha.
    const float outAlpha = texCol.a * meta.baseColor.a * vertCol.a;
    const bool hitIsPbr = (meta.materialFlags & 32u) != 0u;
    const float3 linHitRgb = hitIsPbr
        ? (dxrSrgbToLinearRgb(max(texCol.rgb, 0.0f)) * max(vertCol.rgb, 0.0f) * max(meta.baseColor.rgb, 0.0f))
        : dxrSrgbToLinearRgb(max(texCol.rgb * max(vertCol.rgb, 0.0f) * max(meta.baseColor.rgb, 0.0f), 0.0f));

    // Wildfire R153 (PT Steg 1B): Sample emissive texture (or modulate by baseColor for legacy/PBR glow)
    // so neon club signs, screens, and emissive trims radiate spatially detailed reflections & bounce light.
    if ((meta.samplerHeapIdx & 8u) != 0u)
    {
        const uint emSlot = (meta.samplerHeapIdx >> 16u) & 0x7FFFu;
        if (emSlot >= 6u && emSlot < 32768u)
        {
            Texture2D<float4> emTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + emSlot)];
            outEmissiveTexRgb = dxrSrgbToLinearRgb(max(emTex.SampleLevel(samp, hitUv, safeMipLod).rgb, 0.0f));
        }
    }
    else if ((meta.samplerHeapIdx & 16u) != 0u)
    {
        outEmissiveTexRgb = linHitRgb * 0.45f;
    }

    return float4(linHitRgb, outAlpha);
}
)") + std::string(R"(
void loadDxrVertexUvAndAlpha(uint arenaKind, uint vertIdx, out float2 outUv, out float outAlpha)
{
    outUv = float2(0.0f, 0.0f);
    outAlpha = 1.0f;
    if (arenaKind == 0u)
    {
        const uint maxVerts = (uDxrGeomCounts.x != 0u) ? uDxrGeomCounts.x : 24u;
        if (vertIdx < maxVerts)
        {
            const uint off = vertIdx * 32u;
            outUv = asfloat(gStaticVb.Load2(off + 24u));
        }
    }
    else if (arenaKind == 1u)
    {
        if (vertIdx < uDxrGeomCounts.x)
        {
            const uint off = vertIdx * 36u;
            const uint3 uvCol = gStaticVb.Load3(off + 24u);
            outUv = asfloat(uvCol.xy);
            outAlpha = float((uvCol.z >> 24u) & 0xFFu) * (1.0f / 255.0f);
        }
    }
    else if (arenaKind == 3u)
    {
        const uint skyDynBase = dxrSkyAndDynamicSlotBase();
        if (skyDynBase > 0u)
        {
            StructuredBuffer<float4> skyDynExt = ResourceDescriptorHeap[uSrvHeapFrameBase + skyDynBase];
            const uint maxDynVerts = asuint(skyDynExt[5].x);
            if (vertIdx < maxDynVerts)
            {
                ByteAddressBuffer dynVb = ResourceDescriptorHeap[uSrvHeapFrameBase + skyDynBase + 1u];
                const uint off = vertIdx * 36u;
                const uint3 uvCol = dynVb.Load3(off + 24u);
                outUv = asfloat(uvCol.xy);
                outAlpha = float((uvCol.z >> 24u) & 0xFFu) * (1.0f / 255.0f);
            }
        }
    }
    else
    {
        if (vertIdx < uDxrGeomCounts.z)
        {
            const uint off = vertIdx * 36u;
            const uint3 uvCol = gSkinnedVb.Load3(off + 24u);
            outUv = asfloat(uvCol.xy);
            outAlpha = float((uvCol.z >> 24u) & 0xFFu) * (1.0f / 255.0f);
        }
    }
}

bool sampleDxrCandidateAlphaAndCutoffEx(
    uint instId,
    uint primIdx,
    float2 barycentrics,
    float mipLod,
    out float outAlpha,
    out float outCutoff,
    out bool outIsAlphaBlend)
{
    outAlpha = 1.0f;
    outCutoff = 0.0f;
    outIsAlphaBlend = false;
    if (instId >= uInstanceCount)
    {
        return false;
    }
    const FiredodoGpuInstanceMetaV1 rawMeta = gInstanceMeta[instId];
    const bool isProxyPerVertMat = ((rawMeta.materialFlags & 16777216u) != 0u) && (rawMeta.ormHeapIdx > 0u);
    if (!isProxyPerVertMat && rawMeta.uvScaleAndCutoff.z <= 0.0f)
    {
        return false;
    }
    // Round 56 (ARCH C12): lightweight alpha-only candidate path (skips normal transform,
    // ORM texture fetch, and sRGB-to-linear pow while preserving bit-equivalent alpha test).
    const uint3 tri = loadDxrTriangleIndices(rawMeta, primIdx);
    FiredodoGpuInstanceMetaV1 meta = rawMeta;
    if (isProxyPerVertMat)
    {
        const uint packedMat = (tri.x < uDxrGeomCounts.z) ? gSkinnedVb.Load(tri.x * 36u + 32u) : 0u;
        const uint matOff = min(packedMat & 0xFFFFu, rawMeta.ormHeapIdx - 1u);
        meta = gInstanceMeta[rawMeta.baseColorHeapIdx + matOff];
    }
    outCutoff = meta.uvScaleAndCutoff.z;
    outIsAlphaBlend = (meta.materialFlags & 524288u) != 0u;
    if (outCutoff <= 0.0f)
    {
        return false;
    }
    float2 uv0 = float2(0.0f, 0.0f); float a0 = 1.0f;
    float2 uv1 = float2(0.0f, 0.0f); float a1 = 1.0f;
    float2 uv2 = float2(0.0f, 0.0f); float a2 = 1.0f;
    loadDxrVertexUvAndAlpha(rawMeta.vbArenaKind, tri.x, uv0, a0);
    loadDxrVertexUvAndAlpha(rawMeta.vbArenaKind, tri.y, uv1, a1);
    loadDxrVertexUvAndAlpha(rawMeta.vbArenaKind, tri.z, uv2, a2);

    const float w1 = barycentrics.x;
    const float w2 = barycentrics.y;
    const float w0 = 1.0f - w1 - w2;
    float2 hitUv = applyDxrInstanceTexUv(meta, uv0 * w0 + uv1 * w1 + uv2 * w2);

    const uint dxrSamplerBankBase = min(uSrvHeapFrameBase >> 15u, 2u) * 16u;
    Texture2D<float4> albedoTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(meta.baseColorHeapIdx, 32767u))];
    SamplerState samp = SamplerDescriptorHeap[NonUniformResourceIndex(dxrSamplerBankBase + (meta.samplerHeapIdx & 7u))];
    const float texAlpha = albedoTex.SampleLevel(samp, hitUv, mipLod).a;

    const float vertAlpha = isProxyPerVertMat ? 1.0f : (a0 * w0 + a1 * w1 + a2 * w2);
    outAlpha = texAlpha * meta.baseColor.a * vertAlpha;
    return true;
}

bool sampleDxrCandidateAlphaAndCutoff(
    uint instId,
    uint primIdx,
    float2 barycentrics,
    float mipLod,
    out float outAlpha,
    out float outCutoff)
{
    bool unusedBlend = false;
    return sampleDxrCandidateAlphaAndCutoffEx(instId, primIdx, barycentrics, mipLod, outAlpha, outCutoff, unusedBlend);
}

bool evaluateDxrCandidateAlphaPassed(
    uint instId,
    uint primIdx,
    float2 barycentrics,
    float3x4 objToWorld,
    float stochasticU = 0.5f)
{
    float outAlpha = 1.0f;
    float cutoff = 0.0f;
    bool isAlphaBlend = false;
    if (!sampleDxrCandidateAlphaAndCutoffEx(instId, primIdx, barycentrics, 0.0f, outAlpha, cutoff, isAlphaBlend))
    {
        return true;
    }
    if (isAlphaBlend)
    {
        // Wildfire R156 (PT Steg 5): Stochastic alpha-blend transparency in reflection & bounce rays.
        return outAlpha >= max(stochasticU, 0.02f);
    }
    return outAlpha >= cutoff;
}

// R109 + Wildfire R156: Distance-filtered soft alpha coverage for DXR alpha-masked foliage AND
// continuous physical opacity for alpha-blend glass/translucent shadows (sun + all 128 ReSTIR DI lights).
float evaluateDxrCandidateAlphaCoverage(
    uint instId,
    uint primIdx,
    float2 barycentrics,
    float mipLod)
{
    float outAlpha = 1.0f;
    float cutoff = 0.0f;
    bool isAlphaBlend = false;
    if (!sampleDxrCandidateAlphaAndCutoffEx(instId, primIdx, barycentrics, mipLod, outAlpha, cutoff, isAlphaBlend))
    {
        return 1.0f;
    }
    if (isAlphaBlend)
    {
        // Keep physical fractional shadow opacity for translucent/stained glass (e.g. 50% glass -> 50%
        // shadow) while letting ultra-clear architectural window panes (alpha <= 0.12) transmit full
        // sunlight without dimming rooms and letting dense alpha-blend foliage/curtains/hair (alpha >= 0.7)
        // cast deep shadows.
        if (outAlpha <= 0.12f)
        {
            return 0.0f;
        }
        return (outAlpha < 0.25f)
            ? (smoothstep(0.12f, 0.25f, outAlpha) * outAlpha)
            : saturate(outAlpha);
    }
    const float lo = cutoff * 0.72f;
    const float hi = max(min(cutoff * 1.28f, 0.98f), lo + 0.04f);
    return smoothstep(lo, hi, outAlpha);
}
)") + std::string(R"(
float dxrSkyHash21(float2 p)
{
    p = frac(p * float2(123.34f, 456.21f));
    p += dot(p, p + 45.32f);
    return frac(p.x * p.y);
}

float dxrSkyNoise2D(float2 p)
{
    const float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0f - 2.0f * f);
    const float a = dxrSkyHash21(i);
    const float b = dxrSkyHash21(i + float2(1.0f, 0.0f));
    const float c = dxrSkyHash21(i + float2(0.0f, 1.0f));
    const float d = dxrSkyHash21(i + float2(1.0f, 1.0f));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

float dxrSkyFbm3(float2 p)
{
    float v = 0.0f;
    float a = 0.55f;
    [unroll]
    for (int k = 0; k < 3; ++k)
    {
        v += a * dxrSkyNoise2D(p);
        p = p * 2.07f + float2(13.1f, 7.7f);
        a *= 0.48f;
    }
    return v;
}

// Evaluates the real EEP sky dome (zenith-to-horizon gradient, atmospheric sun halo,
// drifting clouds, and overcast weather dome) for DXR mirror sky misses and water reflections
// instead of sampling the flat gray-biased local probe cubemap.
float3 dxrEvalSkyDomeRadiance(float3 dir, float3 sunDir, float roughMip, SamplerState sClamp)
{
    const uint skyDynBase = dxrSkyAndDynamicSlotBase();
    if (skyDynBase == 0u)
    {
        TextureCube<float4> reflSkyProbeFb = ResourceDescriptorHeap[uSrvHeapFrameBase + 8198u];
        return max(reflSkyProbeFb.SampleLevel(sClamp, dir, roughMip).rgb, float3(0.0f, 0.0f, 0.0f));
    }
    StructuredBuffer<float4> skyExt = ResourceDescriptorHeap[uSrvHeapFrameBase + skyDynBase];
    const float4 skyZenithAndOvercast = skyExt[0];
    const float4 skyHorizonAndHaze = skyExt[1];
    const float4 skyCloudColorAndCov = skyExt[2];
    const float4 skyWeatherDaylight = skyExt[3];
    const float4 skyCloudScrollAndSunUp = skyExt[4];
    if (skyWeatherDaylight.w <= 1e-4f)
    {
        TextureCube<float4> reflSkyProbeFb = ResourceDescriptorHeap[uSrvHeapFrameBase + 8198u];
        return max(reflSkyProbeFb.SampleLevel(sClamp, dir, roughMip).rgb, float3(0.0f, 0.0f, 0.0f));
    }
    const float3 d = dir * rsqrt(max(dot(dir, dir), 1e-8f));
    const float upH = saturate(d.z);
    const float3 zen = max(skyZenithAndOvercast.rgb, float3(0.0f, 0.0f, 0.0f));
    const float3 hor = max(skyHorizonAndHaze.rgb, float3(0.0f, 0.0f, 0.0f));
    float3 col = lerp(hor, zen, pow(upH, 0.52f));
    if (d.z < 0.0f)
    {
        const float downT = saturate(-d.z * 2.5f);
        const float3 waterDeep = max(uDxrWaterFogColor.rgb, hor * 0.25f);
        col = lerp(hor * 0.72f, waterDeep * 0.55f + hor * 0.20f, downT);
    }
    const float roughFade = saturate(1.0f - roughMip * 0.18f);
    if (skyCloudScrollAndSunUp.w > 0.5f && d.z > -0.08f)
    {
        const float sunDot = saturate(dot(d, sunDir));
        const float3 sunCol = max(uDxrIndirectParams.yzw, float3(0.0f, 0.0f, 0.0f));
        const float glow = pow(sunDot, 22.0f) * 0.28f + pow(sunDot, 240.0f) * (1.25f * roughFade + 0.15f);
        col += sunCol * (glow * smoothstep(-0.08f, 0.06f, d.z));
    }
    const float cov = saturate(skyCloudColorAndCov.w);
    if (cov > 0.02f && d.z > 0.01f)
    {
        const float cScale = max(skyCloudScrollAndSunUp.z, 0.05f);
        const float2 domeUv = (d.xy / (d.z + 0.22f)) * (0.95f / max(cScale * 1.4f, 0.25f)) +
            skyCloudScrollAndSunUp.xy * 0.35f;
        const float n = dxrSkyFbm3(domeUv);
        const float thresh = lerp(0.84f, 0.22f, cov);
        const float softEdge = lerp(0.24f, 0.55f, saturate(roughMip * 0.25f));
        const float cMask = smoothstep(thresh, min(thresh + softEdge, 0.99f), n) * smoothstep(0.01f, 0.16f, d.z);
        const float3 cRgb = max(skyCloudColorAndCov.rgb, float3(0.0f, 0.0f, 0.0f));
        col = lerp(col, cRgb, saturate(cMask * (0.92f * roughFade + 0.35f * (1.0f - roughFade))));
    }
    const float closed = saturate(skyZenithAndOvercast.w);
    if (closed > 0.001f)
    {
        const float3 deck = max(skyWeatherDaylight.rgb, float3(0.0f, 0.0f, 0.0f)) * (0.68f + 0.32f * upH);
        col = lerp(col, deck, closed);
    }
    return clamp(col, float3(0.0f, 0.0f, 0.0f), float3(16.0f, 16.0f, 16.0f));
}

// Unified raster-parity sky/probe irradiance evaluation for PT sky misses, multi-bounce,
// reflection hits, water RT, and rigged sky-fill.
// Matches PSLitOpaqueMain: lerp(amblit, irrProbe * probeAmbScale, min(probeAmbScale, 1.0))
// so legacy skies with RenderSkyAutoAdjustLegacy=1 (probeAmbScale=0.01) keep 99% of EEP
// sky ambient instead of losing 99% of sky light!
float3 dxrEvalSkyEnvironmentIrradiance(float3 dir, SamplerState sClamp, float maxCap)
{
    const float3 baseAmb = max(uDxrSkyAmbientAndMode.rgb, float3(0.0f, 0.0f, 0.0f));
    const bool isClassicSky = (uDxrSkyAmbientAndMode.w > 0.5f);
    const bool skyAmbValid = (uDxrSkyTintAndValid.w > 0.5f);
    const float probeScale = uDxrSoftShadowParams.w; // < 0 means no PBR irradiance probe bound

    // Directional hemisphere modulation on amblit (mean over upper cosine hemisphere ~= 1.0)
    // so sky-facing rays carry sky hue/energy while downward/grazing rays carry softer ground bounce.
    const float hemi = saturate(dir.z * 0.5f + 0.5f);
    const float3 skyTint = max(uDxrSkyTintAndValid.rgb, float3(0.0f, 0.0f, 0.0f));
    const float tintLuma = dot(skyTint, float3(0.2126f, 0.7152f, 0.0722f));
    const float ambLuma  = dot(baseAmb, float3(0.2126f, 0.7152f, 0.0722f));
    const float3 tintedSky = (tintLuma > 1e-4f && ambLuma > 1e-4f)
        ? lerp(baseAmb, skyTint * (ambLuma / tintLuma), 0.45f)
        : baseAmb;
    const float3 hemiAmb = lerp(baseAmb * 0.55f, tintedSky * 1.18f, hemi);

    if (!isClassicSky && probeScale >= 0.0f)
    {
        TextureCube<float4> irrProbe = ResourceDescriptorHeap[uSrvHeapFrameBase + 8205u];
        const float3 probeIrr = max(irrProbe.SampleLevel(sClamp, dir, 0.0f).rgb * probeScale, float3(0.0f, 0.0f, 0.0f));
        const float blendW = saturate(probeScale);
        const float3 envIrr = skyAmbValid ? lerp(hemiAmb, probeIrr, blendW) : probeIrr;
        return min(envIrr, float3(maxCap, maxCap, maxCap));
    }

    if (skyAmbValid)
    {
        return min(hemiAmb, float3(maxCap, maxCap, maxCap));
    }
    TextureCube<float4> reflProbe = ResourceDescriptorHeap[uSrvHeapFrameBase + 8198u];
    const float3 reflSky = max(reflProbe.SampleLevel(sClamp, dir, 4.0f).rgb * 0.65f, float3(0.0f, 0.0f, 0.0f));
    if (dot(reflSky, reflSky) > 1e-6f)
    {
        return min(reflSky, float3(maxCap, maxCap, maxCap));
    }
    return min(max(uDxrIndirectParams.yzw * 0.18f, float3(0.0f, 0.0f, 0.0f)), float3(min(maxCap, 0.80f), min(maxCap, 0.80f), min(maxCap, 0.80f)));
}
)") + std::string(R"(
// Wildfire R154c: Unpack per-light emitter clearance (cm in projParams.w[8..15]) so DXR shadow rays
// stop cleanly outside projector -Z front faces and enclosing lamp bulb prims without erasing
// crisp shadows from surrounding streetlamp frames, struts, or club geometry.
float restirComputeEmitterClearance(DxrGpuPunctualLight lt, float3 L, float lightDist)
{
    const uint projCode = uint(max(lt.projParams.w, 0.0f) + 0.5f);
    const float clearCm = float((projCode >> 8u) & 0xFFu);
    if (lt.spotDirAndCosCutoff.w > -0.99f)
    {
        const float frontOffset = (clearCm > 0.5f) ? (clearCm * 0.01f) : 0.14f;
        const float spotLenSq = dot(lt.spotDirAndCosCutoff.xyz, lt.spotDirAndCosCutoff.xyz);
        const float3 spotDir = (spotLenSq > 1e-6f)
            ? (lt.spotDirAndCosCutoff.xyz * rsqrt(spotLenSq))
            : float3(0.0f, 0.0f, -1.0f);
        const float cosRay = max(dot(-L, spotDir), 0.35f);
        return clamp(frontOffset / cosRay, 0.14f, 2.50f);
    }
    return (clearCm > 0.5f)
        ? clamp(clearCm * 0.01f, 0.06f, 0.65f)
        : clamp(lightDist * 0.03f, 0.06f, 0.16f);
}

// Wildfire R154 + R154c + R159f (PT Steg 2): Hardware DXR shadow ray helper for local point lights, spotlights,
// and projectors using InstanceMask 0x04u (local-light shadow casters only — fullbright bulbs/lenses with 0x01u
// and compact light-enclosing lamp housings with 0x03u cast crisp sun shadows without self-shadowing their own light).
// useSecOmm takes leaves and lace as small solid triangles. That is fast and good enough for bounced light, but a
// shadow that is seen, straight or in a mirror, would show the triangles.
float traceDxrPunctualShadowVis(
    float3 origin,
    float3 dir,
    float lightDist,
    float emitterClearance,
    uint maxAlphaSteps,
    float2 jitterXi = float2(0.5f, 0.5f),
    float emitterRadiusM = 0.0f,
    bool useSecOmm = false,
    float receiverBlurM = 0.0f)
{
    const float backoff = (emitterClearance > 0.01f)
        ? emitterClearance
        : clamp(lightDist * 0.03f, 0.06f, 0.16f);
    if (lightDist <= max(backoff + 0.03f, 0.05f))
    {
        return 1.0f;
    }
    float3 rayStart = origin;
    float3 rayDir = dir;
    float rayMaxT = max(lightDist - backoff, 0.02f);
    // Paket 5: Perturb punctual shadow ray across finite emitter disk radius for physically soft area shadows.
    if (emitterRadiusM > 1e-3f && lightDist > 0.25f)
    {
        const float effRad = min(emitterRadiusM, lightDist * 0.18f);
        const float3 upRef = (abs(dir.z) < 0.99f) ? float3(0.0f, 0.0f, 1.0f) : float3(1.0f, 0.0f, 0.0f);
        const float3 tAxis = normalize(cross(upRef, dir));
        const float3 bAxis = cross(dir, tAxis);
        const float diskR = sqrt(saturate(jitterXi.x)) * effRad;
        const float diskPhi = jitterXi.y * 6.2831853f;
        const float3 jitterTarget = dir * lightDist + tAxis * (cos(diskPhi) * diskR) + bAxis * (sin(diskPhi) * diskR);
        rayStart += (jitterTarget - dir * lightDist) * (receiverBlurM / effRad); // light spreads sideways in skin
        const float jLen = length(jitterTarget);
        if (jLen > 1e-4f)
        {
            rayDir = jitterTarget / jLen;
            rayMaxT = max(jLen - backoff, 0.02f);
        }
    }
    RayDesc ray;
    ray.Origin = rayStart;
    ray.Direction = rayDir;
    // Tight 5mm TMin preserves crisp contact shadows on small tabletop props under ReSTIR local lights
    // (rigged avatars already receive 30..65mm normal + 12mm lightDir bias in restirShadowRayOrigin).
    ray.TMin = 0.005f;
    ray.TMax = rayMaxT;

    // Only surfaces that face the lamp stop its light. The ray meets a wall in between on its far side, but
    // it never leaves a solid that the lamp sits inside, and in Second Life many lamps sit in a prim or ceiling.
    FIREDODO_RAYQUERY rq;
    const uint punctualRayFlags =
        RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_CULL_FRONT_FACING_TRIANGLES |
        (useSecOmm ? FIREDODO_RAY_FLAG_SEC_OMM : RAY_FLAG_NONE);
    rq.TraceRayInline(gSceneTlas, punctualRayFlags, 0x04u, ray);
    float trans = 1.0f;
    uint steps = 0u;
    uint emptySkips = 0u;
    while (rq.Proceed() && steps < maxAlphaSteps)
    {
        if (rq.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE)
        {
            const float cov = evaluateDxrCandidateAlphaCoverage(
                rq.CandidateInstanceID(),
                rq.CandidatePrimitiveIndex(),
                rq.CandidateTriangleBarycentrics(),
                0.5f);
            if (cov <= 0.01f && emptySkips < 32u)
            {
                ++emptySkips;
                continue;
            }
            ++steps;
            if (cov >= 0.98f)
            {
                rq.CommitNonOpaqueTriangleHit();
                rq.Abort();
                return 0.0f;
            }
            trans *= (1.0f - cov);
            if (trans <= 0.02f)
            {
                rq.CommitNonOpaqueTriangleHit();
                rq.Abort();
                return 0.0f;
            }
        }
        else
        {
            ++steps;
        }
    }
    return (rq.CommittedStatus() == COMMITTED_TRIANGLE_HIT) ? 0.0f : saturate(trans);
}

// Wildfire R154 (PT Steg 2): Evaluate ALL up to 128 local punctual lights on secondary reflection/bounce hits
// using Resampled Importance Sampling (RIS) + hardware DXR shadow ray when ReSTIR DI is active, preventing
// club lights from bleeding through walls into reflections or indirect diffuse bounce.
float3 evaluateDxrPunctualLightsAtHit(
    float3 hitWorldPos,
    float3 hitN,
    uint maxLights,
    uint2 px = uint2(0u, 0u),
    uint frameIdx = 0u,
    uint dimSalt = 2u,
    bool seenInMirror = false)
{
    StructuredBuffer<DxrGpuPunctualLight> gDxrPunctualLights = ResourceDescriptorHeap[uSrvHeapFrameBase + 8212u];
    uint lightSpan = 0u;
    if (uDxrRestirParams0.x > 0.5f)
    {
        // SRV 8212 always allocates max(1, punctualLightCount) elements and uDxrRestirParams0.x is clamped to <= 512,
        // so reading the bound from CB avoids millions of per-hit GetDimensions (TXQ) queries per frame.
        lightSpan = min(uint(uDxrRestirParams0.x + 0.5f), 512u);
    }
    else
    {
        uint pLightCount = 0u;
        uint pLightStride = 0u;
        gDxrPunctualLights.GetDimensions(pLightCount, pLightStride);
        lightSpan = min(pLightCount, maxLights);
    }
    if (lightSpan == 0u)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const uint activeCount = (uDxrSoftShadowParams.z > 0.5f)
        ? min(uint(uDxrSoftShadowParams.z + 0.5f), lightSpan)
        : lightSpan;

    const bool traceSecShadow = ((uDxrFlags.z & 4u) != 0u);
    const float3 hitCamRel = hitWorldPos - uDxrCameraOriginAndRoughCut.xyz;

    // Cluster-selected secondary DXR lighting: project in-frustum reflection/GI bounce hits into
    // the 16x9x24 clustered light grid (SRV 8233/8234) so up to 512 club lights stay fast & flicker-free.
    bool useSecCluster = false;
    uint secClusterOffset = 0u;
    uint effSpan = lightSpan;
    const bool hasSecViewProj = (abs(uDxrViewProj[0][0]) + abs(uDxrViewProj[1][1]) + abs(uDxrViewProj[2][2]) + abs(uDxrViewProj[3][2])) > 1e-4f;
    if (((uDxrFlags.z & 8u) != 0u) && hasSecViewProj)
    {
        const float4 cClip = mul(uDxrViewProj, float4(hitCamRel, 1.0f));
        if (cClip.w > 1e-4f)
        {
            const float2 cNdc = cClip.xy * rcp(cClip.w);
            const float2 cUv = float2(0.5f + 0.5f * cNdc.x, 0.5f - 0.5f * cNdc.y);
            if (cUv.x >= -0.02f && cUv.x <= 1.02f && cUv.y >= -0.02f && cUv.y <= 1.02f)
            {
                const uint tx = min(uint(max(floor(saturate(cUv.x) * 16.0f), 0.0f)), 15u);
                const uint ty = min(uint(max(floor(saturate(cUv.y) * 9.0f), 0.0f)), 8u);
                const float cNear = clamp(uDxrRestirParams0.z, 0.05f, 16.0f);
                const float cFar  = max(uDxrRestirParams0.w, 512.0f);
                const float logZ  = log2(max(cClip.w, cNear) / cNear) / max(log2(cFar / cNear), 1e-4f);
                const uint tz = min(uint(max(floor(saturate(logZ) * 24.0f), 0.0f)), 23u);
                const uint clusterIdx = (tz * 9u + ty) * 16u + tx;
                StructuredBuffer<uint2> gSecClusterGrid = ResourceDescriptorHeap[uSrvHeapFrameBase + 8233u];
                const uint2 gridEntry = gSecClusterGrid[clusterIdx];
                secClusterOffset = gridEntry.x;
                effSpan = min(gridEntry.y, 128u);
                if (effSpan == 0u)
                {
                    return float3(0.0f, 0.0f, 0.0f);
                }
                useSecCluster = true;
            }
        }
    }
    StructuredBuffer<uint> gSecClusterIdx = ResourceDescriptorHeap[uSrvHeapFrameBase + 8234u];

    if (!traceSecShadow)
    {
        float3 accum = float3(0.0f, 0.0f, 0.0f);
)") + std::string(R"(
        const uint pLoopCount = min(effSpan, maxLights);
        [loop]
        for (uint idx = 0u; idx < pLoopCount; ++idx)
        {
            const uint li = useSecCluster ? gSecClusterIdx[secClusterOffset + idx] : idx;
            if (li >= lightSpan) { continue; }
            const float4 posRad = gDxrPunctualLights[li].posCamRelAndRadius;
            const float rad = posRad.w;
            if (rad <= 1e-4f) { continue; }
            const float3 toL = posRad.xyz - hitCamRel;
            const float distSq = dot(toL, toL);
            const float radSq = rad * rad;
            if (distSq >= radSq) { continue; }
            const float invD = rsqrt(max(distSq, 1e-6f));
            const float3 Lp = toL * invD;
            const float pNdotL = saturate(dot(hitN, Lp));
            if (pNdotL <= 1e-4f) { continue; }
            const float4 colFall = gDxrPunctualLights[li].colorLinearAndFalloff;
            const float dNorm = saturate((distSq * invD) * rcp(max(rad, 1e-4f)));
            const float d2 = dNorm * dNorm;
            const float win = saturate(1.0f - d2 * d2);
            const float fallEff = clamp(colFall.w, 0.0f, 4.0f);
            const float baseA = 1.0f - saturate((dNorm + fallEff) * rcp(1.0f + fallEff));
            const float dAtten = (baseA * baseA) * (win * win) * 2.0f;
            float sAtten = 1.0f;
            const float4 spotCut = gDxrPunctualLights[li].spotDirAndCosCutoff;
            if (spotCut.w > -0.99f)
            {
                const float cTheta = dot(-Lp, normalize(spotCut.xyz));
                if (cTheta <= spotCut.w) { continue; }
                sAtten = smoothstep(spotCut.w, min(1.0f, spotCut.w + max(0.02f, (1.0f - spotCut.w) * 0.25f)), cTheta);
            }
            accum += max(colFall.rgb, 0.0f) * (pNdotL * dAtten * sAtten);
        }
        return accum;
    }

    // I12c + Glossy & Mirror Reflection Full-Scan Determinism:
    // Reflections (planar mirrors, smooth chrome, glossy PBR glass, brushed metal, water, and mirror alpha
    // overlays) frequently look behind the camera where the view-frustum cluster grid is unavailable
    // (useSecCluster=false). Subsampling 32/256 lights with invSourceScale=8x turned every reflected lamp
    // sphere into 8x salt-and-pepper fireflies (displayed raw in ReBLUR-bypassed mirrors and boiling through
    // glossy PBR). Reflections always full-scan all lights using a fast 16B L1-cached sphere early-out:
    // sharp ReBLUR-bypassed mirrors (isSharpMirrorRefl) trace Top-6 deterministically with full alpha shadows,
    // while ReBLUR-denoised glossy PBR reflections and overlays trace Top-2 + 1 unbiased RIS tail with SEC_OMM.
    const bool isSharpMirrorRefl = seenInMirror && (maxLights > 12u);
    const bool fullScan = seenInMirror
        ? true
        : (useSecCluster
            ? (effSpan <= 32u)
            : ((lightSpan <= 32u) || (activeCount <= 32u && lightSpan <= 48u)));
    const bool detTop2Refl = fullScan && (dimSalt == 2u);
    const bool detTopRefl = detTop2Refl || (fullScan && seenInMirror);
    const uint detTopCount = isSharpMirrorRefl ? 6u : 2u;
    const uint candCount = fullScan ? effSpan : 32u;
    const float invSourceScale = fullScan ? 1.0f : (float(effSpan) / 32.0f);
    uint rng = (px.x * 1973u) ^ (px.y * 9277u) ^ (frameIdx * 26699u) ^ (dimSalt * 747796405u) ^ 0x9E3779B9u;
    float  topPdf[6] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
    float3 topRad[6] = {
        float3(0.0f, 0.0f, 0.0f), float3(0.0f, 0.0f, 0.0f), float3(0.0f, 0.0f, 0.0f),
        float3(0.0f, 0.0f, 0.0f), float3(0.0f, 0.0f, 0.0f), float3(0.0f, 0.0f, 0.0f)
    };
    uint   topLi[6]  = { 0u, 0u, 0u, 0u, 0u, 0u };
    float  wSum = 0.0f;
    float  winPdf = 0.0f;
    float3 winRad = float3(0.0f, 0.0f, 0.0f);
    uint   winLi = 0u;

    [loop]
    for (uint ci = 0u; ci < candCount; ++ci)
    {
        uint srcIdx = ci;
        if (!fullScan)
        {
            rng = rng * 747796405u + 2891336453u;
            const uint rh = ((rng >> ((rng >> 28u) + 4u)) ^ rng) * 277803737u;
            const uint rOut = (rh >> 22u) ^ rh;
            srcIdx = min((ci * effSpan + (rOut % effSpan)) / candCount, effSpan - 1u);
        }
        const uint li = useSecCluster ? gSecClusterIdx[secClusterOffset + srcIdx] : srcIdx;
        if (li >= lightSpan) { continue; }

        // Fast 16-byte L1-cached sphere & back-face rejection skips >95% of sim lights before loading 128B struct.
        const float4 posRad = gDxrPunctualLights[li].posCamRelAndRadius;
        const float rad = posRad.w;
        if (rad <= 1e-4f) { continue; }
        const float3 toL = posRad.xyz - hitCamRel;
        const float distSq = dot(toL, toL);
        const float radSq = rad * rad;
        if (distSq >= radSq) { continue; }
        const float invD = rsqrt(max(distSq, 1e-6f));
        const float3 Lp = toL * invD;
        const float pNdotL = saturate(dot(hitN, Lp));
        if (pNdotL <= 1e-4f) { continue; }

        const float4 colFall = gDxrPunctualLights[li].colorLinearAndFalloff;
        const float dNorm = saturate((distSq * invD) * rcp(max(rad, 1e-4f)));
        const float d2 = dNorm * dNorm;
        const float win = saturate(1.0f - d2 * d2);
        const float fallEff = clamp(colFall.w, 0.0f, 4.0f);
        const float baseA = 1.0f - saturate((dNorm + fallEff) * rcp(1.0f + fallEff));
        const float dAtten = (baseA * baseA) * (win * win) * 2.0f;
        const float maxCol = max(colFall.r, max(colFall.g, colFall.b));
        if (maxCol * (pNdotL * dAtten) <= 1e-4f) { continue; }

        float sAtten = 1.0f;
        float3 secCookieRgb = float3(1.0f, 1.0f, 1.0f);
        const float4 secProjParams = gDxrPunctualLights[li].projParams;
        const uint secProjCode = uint(max(secProjParams.w, 0.0f) + 0.5f);
        if ((secProjCode & 1u) != 0u)
        {
            const float3 secSpotDir = normalize(gDxrPunctualLights[li].spotDirAndCosCutoff.xyz);
            if (dot(-Lp, secSpotDir) <= 0.0f) { continue; }
            const float4 pClip = mul(gDxrPunctualLights[li].worldCamRelToProjUvClip, float4(hitCamRel, 1.0f));
            if (pClip.w <= 1e-5f) { continue; }
            const float2 pUv = pClip.xy * rcp(pClip.w);
            if (pUv.x <= 0.0f || pUv.x >= 1.0f || pUv.y <= 0.0f || pUv.y >= 1.0f) { continue; }
            const float2 b2 = min(pUv, 1.0f - pUv);
            sAtten = smoothstep(0.0f, 0.025f, min(b2.x, b2.y));
            const uint secCookieSlot = uint(max(secProjParams.x, 0.0f) + 0.5f);
            if (secCookieSlot > 0u)
            {
                const uint dxrSamplerBankBase = min(uSrvHeapFrameBase >> 15u, 2u) * 16u;
                SamplerState sClampUnbiased = SamplerDescriptorHeap[dxrSamplerBankBase + 8u];
                Texture2D<float4> cookieTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(secCookieSlot, 32767u))];
                const float secDist = distSq * invD;
                const float focusMip = saturate((secDist - secProjParams.z) / max(rad, 0.1f)) * 5.0f;
                const float4 cookieS = cookieTex.SampleLevel(sClampUnbiased, pUv, focusMip);
                secCookieRgb = dxrSrgbToLinearRgb(saturate(cookieS.rgb)) * cookieS.a;
            }
        }
        else
        {
            const float4 secSpotCut = gDxrPunctualLights[li].spotDirAndCosCutoff;
            if (secSpotCut.w > -0.99f)
            {
                const float cTheta = dot(-Lp, normalize(secSpotCut.xyz));
                if (cTheta <= secSpotCut.w) { continue; }
                sAtten = smoothstep(secSpotCut.w, min(1.0f, secSpotCut.w + max(0.02f, (1.0f - secSpotCut.w) * 0.25f)), cTheta);
            }
        }
        const float3 cRad = max(colFall.rgb, 0.0f) * secCookieRgb * (pNdotL * dAtten * sAtten);
        const float pHat = dot(cRad, float3(0.2126f, 0.7152f, 0.0722f));
        if (pHat <= 1e-6f) { continue; }

        float resPdf = pHat;
        float3 resRad = cRad;
        uint resLi = li;
        // Branch-select fixed slots (5 vs 1) instead of runtime array indexing topPdf[lastTopSlot]
        // so DXC keeps topPdf[6]/topRad[6]/topLi[6] in registers rather than spilling to local memory.
        const float lastTopPdf = isSharpMirrorRefl ? topPdf[5] : topPdf[1];
        if (detTopRefl && pHat > lastTopPdf)
        {
            resPdf = lastTopPdf;
            resRad = isSharpMirrorRefl ? topRad[5] : topRad[1];
            resLi  = isSharpMirrorRefl ? topLi[5]  : topLi[1];
            float insPdf = pHat;
            float3 insRad = cRad;
            uint insLi = li;
            [unroll]
            for (uint ti = 0u; ti < 6u; ++ti)
            {
                if (ti < detTopCount && insPdf > topPdf[ti])
                {
                    const float tmpP = topPdf[ti];
                    const float3 tmpR = topRad[ti];
                    const uint tmpL = topLi[ti];
                    topPdf[ti] = insPdf;
                    topRad[ti] = insRad;
                    topLi[ti] = insLi;
                    insPdf = tmpP;
                    insRad = tmpR;
                    insLi = tmpL;
                }
            }
        }
        if (resPdf > 1e-6f)
        {
            rng = rng * 747796405u + 2891336453u;
            const uint rhU = ((rng >> ((rng >> 28u) + 4u)) ^ rng) * 277803737u;
            const uint rOutU = (rhU >> 22u) ^ rhU;
            const float w = resPdf * invSourceScale;
            wSum += w;
            const float u = float(rOutU & 0x00FFFFFFu) * (1.0f / 16777216.0f);
            if (u * wSum < w)
            {
                winPdf = resPdf;
                winRad = resRad;
                winLi = resLi;
            }
        }
    }
    const float3 shadowOriginHit = hitWorldPos + hitN * 0.02f;
    const uint leafSteps = isSharpMirrorRefl ? 12u : 4u;
    const bool useSecOmmPunctual = !isSharpMirrorRefl;
    float3 totalRad = float3(0.0f, 0.0f, 0.0f);
    if (detTopRefl)
    {
        [unroll]
        for (uint tk = 0u; tk < 6u; ++tk)
        {
            if (tk < detTopCount && topPdf[tk] > 1e-6f)
            {
                const DxrGpuPunctualLight ltTop = gDxrPunctualLights[topLi[tk]];
                const float3 toTop = ltTop.posCamRelAndRadius.xyz - hitCamRel;
                const float topDistSq = dot(toTop, toTop);
                const float topInvD = rsqrt(max(topDistSq, 1e-6f));
                const float3 topDir = toTop * topInvD;
                const float topDist = topDistSq * topInvD;
                const float topClear = restirComputeEmitterClearance(ltTop, topDir, topDist);
                const float visTop = traceDxrPunctualShadowVis(shadowOriginHit, topDir, topDist, topClear, leafSteps, float2(0.5f, 0.5f), 0.0f, useSecOmmPunctual);
                if (visTop > 0.01f)
                {
                    totalRad += topRad[tk] * visTop;
                }
            }
        }
    }
    if (winPdf > 1e-6f && wSum > 1e-6f)
    {
        const DxrGpuPunctualLight ltWin = gDxrPunctualLights[winLi];
        const float3 toWin = ltWin.posCamRelAndRadius.xyz - hitCamRel;
        const float winDistSq = dot(toWin, toWin);
        const float winInvD = rsqrt(max(winDistSq, 1e-6f));
        const float3 winDir = toWin * winInvD;
        const float winDist = winDistSq * winInvD;
        const float winClear = restirComputeEmitterClearance(ltWin, winDir, winDist);
        const float vis = traceDxrPunctualShadowVis(shadowOriginHit, winDir, winDist, winClear, leafSteps, float2(0.5f, 0.5f), 0.0f, useSecOmmPunctual);
        if (vis > 0.01f)
        {
            const float maxRisW = detTopRefl ? (isSharpMirrorRefl ? 6.0f : 12.0f) : ((dimSalt == 2u) ? 32.0f : 512.0f);
            const float risW = min(wSum / max(winPdf, 1e-6f), maxRisW);
            totalRad += winRad * (vis * risW);
        }
    }
    const float totLuma = dot(totalRad, float3(0.2126f, 0.7152f, 0.0722f));
    const float maxHitLuma = (dimSalt == 2u) ? 10.0f : 12.0f;
    if (totLuma > maxHitLuma)
    {
        totalRad *= (maxHitLuma / totLuma);
    }
    return totalRad;
}
)") + std::string(R"(

float3 unprojectDxrPoint(float2 ndcXy, float depthVal)
{
    const float4 h = mul(uDxrInvViewProj, float4(ndcXy, depthVal, 1.0f));
    const float invW = (abs(h.w) > 1e-7f) ? (1.0f / h.w) : 1.0f;
    float3 p = h.xyz * invW;
    if ((uDxrFlags.y & 1u) != 0u)
    {
        p += uDxrCameraOriginAndRoughCut.xyz;
    }
    return p;
}

// Wildfire R153 (PT Steg 1C): Per-pixel Owen-scrambled 2D Sobol sampler (Burley 2020).
// Uses a full-avalanche per-pixel seed so adjacent pixels are completely decorrelated (zero
// 4x4/8x8 diagonal parity waves under DLSS-RR/ReBLUR) while each pixel visits all 16/64/4096
// (0,2)-net strata cleanly across frames.
uint dxrSobolHash32(uint h)
{
    h ^= h >> 16u;
    h *= 0x7feb352du;
    h ^= h >> 15u;
    h *= 0x846ca68bu;
    h ^= h >> 16u;
    return h;
}

uint dxrLaineKarrasPermute(uint x, uint seed)
{
    x += seed;
    x ^= x * 0x6c50b47cu;
    x ^= x * 0xb82f1e52u;
    x ^= x * 0xc7afe638u;
    x ^= x * 0x8d22f6e6u;
    return x;
}

uint dxrOwenHash(uint x, uint seed)
{
    return reversebits(dxrLaineKarrasPermute(reversebits(x), seed));
}

float2 dxrSampleOwenSobol2D(uint2 px, uint frameIdx, uint dimSalt)
{
    const uint sampleIdx = frameIdx & 4095u;
    const uint seed0 = dxrSobolHash32(
        (px.x * 0x9E3779B9u) ^
        dxrSobolHash32((px.y * 0x85EBCA6Bu) ^ (dimSalt * 0xC2B2AE35u)));
    const uint seed1 = dxrSobolHash32(seed0 ^ 0x63D83595u);
    const uint s0 = reversebits(sampleIdx);
    uint s1 = 0u;
    uint v = 0x80000000u;
    uint idx = sampleIdx;
    [unroll]
    for (uint b = 0u; b < 12u; ++b)
    {
        if ((idx & 1u) != 0u)
        {
            s1 ^= v;
        }
        v ^= (v >> 1u);
        idx >>= 1u;
    }
    const uint o0 = dxrOwenHash(s0, seed0);
    const uint o1 = dxrOwenHash(s1, seed1);
    return float2(
        float(o0 >> 8u) * (1.0f / 16777216.0f),
        float(o1 >> 8u) * (1.0f / 16777216.0f));
}

// How much of the light around a rough surface reflects: x times its colour at right angles, plus y.
float2 dxrRoughReflectance(float roughness, float ndotv)
{
    const float4 r = roughness * float4(-1.0f, -0.0275f, -0.572f, 0.022f) + float4(1.0f, 0.0425f, 1.04f, -0.04f);
    const float a004 = min(r.x * r.x, exp2(-9.28f * ndotv)) * r.x + r.y;
    return float2(-1.04f, 1.04f) * a004 + r.zw;
}

// R82 (DXR 6.4) + R153 + Fas 3 S6: Dupuy & Benyoub (2023) Spherical-Cap GGX VNDF reflection ray generator.
// Samples only microfacet normals visible from V (zero wasted rays below horizon at grazing angles).
float3 sampleDxrGgxReflectionDir(float3 worldN, float3 incidentDir, float roughness, uint2 px, uint frameIdx)
{
    const float3 mirrorDir = normalize(reflect(incidentDir, worldN));
    if (roughness <= 0.08f)
    {
        return mirrorDir;
    }
    const float2 xi = dxrSampleOwenSobol2D(px, frameIdx, 0u);
    // Mild upper-tail cap (0.90) tames extreme 1-spp grazing outliers while preserving visible lobe width.
    const float u1 = clamp(xi.x * 0.90f, 0.0005f, 0.90f);
    const float phi = 6.2831853f * xi.y;
    float sPhi = 0.0f;
    float cPhi = 1.0f;
    sincos(phi, sPhi, cPhi);

    const float a = clamp(roughness * roughness, 0.004f, 0.55f);
    const float3 upRef = (abs(worldN.z) < 0.999f) ? float3(0.0f, 0.0f, 1.0f) : float3(1.0f, 0.0f, 0.0f);
    const float3 T = normalize(cross(upRef, worldN));
    const float3 B = cross(worldN, T);
    const float3 V = -incidentDir;
    const float3 vL = float3(dot(V, T), dot(V, B), max(dot(V, worldN), 1e-4f));
    const float3 vH = normalize(float3(a * vL.x, a * vL.y, vL.z));
    const float z = (1.0f - u1) * (1.0f + vH.z) - vH.z;
    const float sinT = sqrt(saturate(1.0f - z * z));
    const float3 c = float3(sinT * cPhi, sinT * sPhi, z);
    const float3 hHem = c + vH;
    const float3 hLocal = normalize(float3(a * hHem.x, a * hHem.y, max(hHem.z, 1e-5f)));
    const float3 H = normalize(T * hLocal.x + B * hLocal.y + worldN * hLocal.z);
    const float3 ggxDir = normalize(reflect(incidentDir, H));
    return (dot(ggxDir, worldN) > 0.005f) ? ggxDir : mirrorDir;
}
)") + std::string(R"(
// ============================================================================
// Wildfire R155 (Path Tracing Steg 4): World-Space Multi-Resolution Spatial
// Hash Radiance Cache (100% custom LGPL-clean HLSL, SHaRC principles).
// Slots: 8248=Keys UAV, 8249=Accum UAV, 8250=Resolved SRV, 8251=Resolved UAV.
// ============================================================================
uint dxrRadCacheMix32(uint h)
{
    h ^= h >> 16u;
    h *= 0x7feb352du;
    h ^= h >> 15u;
    h *= 0x846ca68bu;
    h ^= h >> 16u;
    return h;
}

void dxrRadCacheBuildKey(
    float3 worldPos,
    float3 worldN,
    float3 camOrigin,
    out uint outKeyLo,
    out uint outKeyHi,
    out uint outLevel)
{
    const float distToCam = length(worldPos - camOrigin);
    const float baseCell = max(uDxrMultiBounceParams.y, 0.15f);
    const float logLv = floor(log2(max(distToCam * 0.125f, 1.0f)));
    outLevel = uint(clamp(logLv, 0.0f, 5.0f));
    const float cellSize = baseCell * exp2(float(outLevel));
    const int3 c = int3(floor(worldPos / cellSize));
    // 26-direction normal quantization ({-1,0,+1}^3) isolates opposite sides of thin walls.
    const int3 nb = clamp(int3(floor(worldN * 1.49f + 0.5f)), int3(-1, -1, -1), int3(1, 1, 1));
    const uint nCode = uint((nb.x + 1) + (nb.y + 1) * 3 + (nb.z + 1) * 9);

    const uint ux = asuint(c.x);
    const uint uy = asuint(c.y);
    const uint uz = asuint(c.z);
    uint h0 = dxrRadCacheMix32(ux ^ 0x9E3779B9u);
    h0 = dxrRadCacheMix32(h0 ^ (uy * 0x85EBCA6Bu));
    h0 = dxrRadCacheMix32(h0 ^ (uz * 0xC2B2AE35u));
    h0 = dxrRadCacheMix32(h0 ^ ((outLevel << 8u) | nCode));

    uint h1 = dxrRadCacheMix32((uz ^ 0x27D4EB2Du) + (ux * 0x165667B1u));
    h1 = dxrRadCacheMix32(h1 ^ (uy * 0x9E3779B1u) ^ ((nCode << 16u) | (outLevel + 17u)));

    outKeyLo = (h0 == 0u) ? 1u : h0;
    outKeyHi = (h1 == 0u) ? 1u : h1;
}

float4 dxrRadCacheLookup(float3 worldPos, float3 worldN, float3 camOrigin)
{
    const uint cap = uDxrRadCacheParams.x;
    if (cap == 0u || (uDxrRadCacheParams.z & 2u) == 0u)
    {
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    }
    const uint mask = cap - 1u;
    uint keyLo = 1u;
    uint keyHi = 1u;
    uint level = 0u;
    dxrRadCacheBuildKey(worldPos, worldN, camOrigin, keyLo, keyHi, level);

    RWStructuredBuffer<uint4> gKeys = ResourceDescriptorHeap[uSrvHeapFrameBase + 8248u];
    StructuredBuffer<float4> gResolved = ResourceDescriptorHeap[uSrvHeapFrameBase + 8250u];
    const uint baseSlot = (keyLo ^ (keyHi * 0x9E3779B9u)) & mask;
    [unroll]
    for (uint p = 0u; p < 4u; ++p)
    {
        const uint slot = (baseSlot + p) & mask;
        const uint4 k = gKeys[slot];
        if (k.x == keyLo && k.y == keyHi)
        {
            const float4 val = gResolved[slot];
            if (all(isfinite(val)) && val.a > 0.0f)
            {
                return float4(max(val.rgb, 0.0f), saturate(val.a));
            }
            return float4(0.0f, 0.0f, 0.0f, 0.0f);
        }
        if (k.x == 0u)
        {
            break;
        }
    }
    return float4(0.0f, 0.0f, 0.0f, 0.0f);
}

void dxrRadCacheAccumulate(float3 worldPos, float3 worldN, float3 camOrigin, float3 irradRgb)
{
    const uint cap = uDxrRadCacheParams.x;
    if (cap == 0u || (uDxrRadCacheParams.z & 2u) == 0u || !all(isfinite(irradRgb)))
    {
        return;
    }
    const float3 safeRad = clamp(irradRgb, float3(0.0f, 0.0f, 0.0f), float3(6.0f, 6.0f, 6.0f));
    const uint mask = cap - 1u;
    uint keyLo = 1u;
    uint keyHi = 1u;
    uint level = 0u;
    dxrRadCacheBuildKey(worldPos, worldN, camOrigin, keyLo, keyHi, level);

    RWStructuredBuffer<uint4> gKeys  = ResourceDescriptorHeap[uSrvHeapFrameBase + 8248u];
    RWStructuredBuffer<uint4> gAccum = ResourceDescriptorHeap[uSrvHeapFrameBase + 8249u];
    const uint frameIdx = uDxrRadCacheParams.w;
    const uint baseSlot = (keyLo ^ (keyHi * 0x9E3779B9u)) & mask;
    const uint qR = uint(safeRad.r * 1024.0f + 0.5f);
    const uint qG = uint(safeRad.g * 1024.0f + 0.5f);
    const uint qB = uint(safeRad.b * 1024.0f + 0.5f);

    [unroll]
    for (uint p = 0u; p < 4u; ++p)
    {
        const uint slot = (baseSlot + p) & mask;
        uint prevKey = 0u;
        InterlockedCompareExchange(gKeys[slot].x, 0u, keyLo, prevKey);
        if (prevKey == 0u)
        {
            gKeys[slot].y = keyHi;
            gKeys[slot].z = frameIdx;
            gKeys[slot].w = level;
            InterlockedAdd(gAccum[slot].x, qR);
            InterlockedAdd(gAccum[slot].y, qG);
            InterlockedAdd(gAccum[slot].z, qB);
            InterlockedAdd(gAccum[slot].w, 1u);
            return;
        }
        if (prevKey == keyLo && gKeys[slot].y == keyHi)
        {
            gKeys[slot].z = frameIdx;
            InterlockedAdd(gAccum[slot].x, qR);
            InterlockedAdd(gAccum[slot].y, qG);
            InterlockedAdd(gAccum[slot].z, qB);
            InterlockedAdd(gAccum[slot].w, 1u);
            return;
        }
    }
}
)") + std::string(R"(
// ============================================================================
// Wildfire Phase 2 (Neural Radiance Cache - SM 6.6 FP16, SM 6.10 linalg-ready)
// 6-level Tetrahedral Multi-Resolution Hash Grid (0.20m..6.40m, 32768 entries/lv)
// + Streaming 16->32->32->6 Dual-Head FP16 MLP (indirectIrrad + totalIrrad).
// Slots reused cleanly when nrcActive (bit 7 of uDxrRadCacheParams.z):
//   8248 = gNrcSamples UAV (uint4, 1 header + 16384 * 2 uint4s = 512 KB)
//   8250 = gNrcInfer   SRV (uint, 900 MLP pairs + 196608 hash pairs = 772 KB)
// ============================================================================
uint dxrNrcHashCoord(int3 c, uint lv)
{
    uint h = (asuint(c.x) * 73856093u) ^ (asuint(c.y) * 19349663u) ^ (asuint(c.z) * 83492791u) ^ (lv * 2654435761u);
    h ^= (h >> 15u);
    return h & 32767u;
}

float2 dxrNrcUnpackHalf2(uint u)
{
    return float2(f16tof32(u & 0xFFFFu), f16tof32(u >> 16u));
}

uint dxrNrcPackHalf2(float a, float b)
{
    return (f32tof16(a) & 0xFFFFu) | ((f32tof16(b) & 0xFFFFu) << 16u);
}

uint dxrNrcPackOctN32(float3 n)
{
    const float3 an = abs(n);
    float2 p = n.xy * rcp(max(an.x + an.y + an.z, 1e-6f));
    if (n.z < 0.0f)
    {
        p = (1.0f - abs(p.yx)) * float2(p.x >= 0.0f ? 1.0f : -1.0f, p.y >= 0.0f ? 1.0f : -1.0f);
    }
    const uint ix = uint(clamp(p.x * 0.5f + 0.5f, 0.0f, 1.0f) * 65535.0f + 0.5f);
    const uint iy = uint(clamp(p.y * 0.5f + 0.5f, 0.0f, 1.0f) * 65535.0f + 0.5f);
    return (ix & 0xFFFFu) | ((iy & 0xFFFFu) << 16u);
}

float2 dxrNrcLookupHashLevel(ByteAddressBuffer gInfer, float3 pos, uint lv, float invCellSize)
{
    const float3 gp = pos * invCellSize;
    const int3 c0 = int3(floor(gp));
    const float3 f = gp - float3(c0);

    int3 i1;
    int3 i2;
    float w0;
    float w1;
    float w2;
    float w3;
    if (f.x >= f.y)
    {
        if (f.y >= f.z)
        {
            i1 = int3(1, 0, 0); i2 = int3(1, 1, 0);
            w0 = 1.0f - f.x; w1 = f.x - f.y; w2 = f.y - f.z; w3 = f.z;
        }
        else if (f.x >= f.z)
        {
            i1 = int3(1, 0, 0); i2 = int3(1, 0, 1);
            w0 = 1.0f - f.x; w1 = f.x - f.z; w2 = f.z - f.y; w3 = f.y;
        }
        else
        {
            i1 = int3(0, 0, 1); i2 = int3(1, 0, 1);
            w0 = 1.0f - f.z; w1 = f.z - f.x; w2 = f.x - f.y; w3 = f.y;
        }
    }
    else
    {
        if (f.x >= f.z)
        {
            i1 = int3(0, 1, 0); i2 = int3(1, 1, 0);
            w0 = 1.0f - f.y; w1 = f.y - f.x; w2 = f.x - f.z; w3 = f.z;
        }
        else if (f.y >= f.z)
        {
            i1 = int3(0, 1, 0); i2 = int3(0, 1, 1);
            w0 = 1.0f - f.y; w1 = f.y - f.z; w2 = f.z - f.x; w3 = f.x;
        }
        else
        {
            i1 = int3(0, 0, 1); i2 = int3(0, 1, 1);
            w0 = 1.0f - f.z; w1 = f.z - f.y; w2 = f.y - f.x; w3 = f.x;
        }
    }

    const uint base = 900u + lv * 32768u;
    const float2 v0 = dxrNrcUnpackHalf2(gInfer.Load((base + dxrNrcHashCoord(c0, lv)) << 2u));
    const float2 v1 = dxrNrcUnpackHalf2(gInfer.Load((base + dxrNrcHashCoord(c0 + i1, lv)) << 2u));
    const float2 v2 = dxrNrcUnpackHalf2(gInfer.Load((base + dxrNrcHashCoord(c0 + i2, lv)) << 2u));
    const float2 v3 = dxrNrcUnpackHalf2(gInfer.Load((base + dxrNrcHashCoord(c0 + int3(1, 1, 1), lv)) << 2u));
    return v0 * w0 + v1 * w1 + v2 * w2 + v3 * w3;
}

float dxrNrcDot4Pairs(uint4 w4, float2 x0, float2 x1, float2 x2, float2 x3)
{
    return dot(dxrNrcUnpackHalf2(w4.x), x0)
         + dot(dxrNrcUnpackHalf2(w4.y), x1)
         + dot(dxrNrcUnpackHalf2(w4.z), x2)
         + dot(dxrNrcUnpackHalf2(w4.w), x3);
}

float3 dxrNrcInfer(float3 worldPos, float3 worldN, bool wantTotal)
{
    if (uDxrRadCacheParams.x == 0u || (uDxrRadCacheParams.z & 128u) == 0u)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    ByteAddressBuffer gInfer = ResourceDescriptorHeap[uSrvHeapFrameBase + 8250u];
    const float3 pHash = worldPos + worldN * 0.05f;
    float2 xPair[8];
    xPair[0] = dxrNrcLookupHashLevel(gInfer, pHash, 0u, 5.0f);
    xPair[1] = dxrNrcLookupHashLevel(gInfer, pHash, 1u, 2.5f);
    xPair[2] = dxrNrcLookupHashLevel(gInfer, pHash, 2u, 1.25f);
    xPair[3] = dxrNrcLookupHashLevel(gInfer, pHash, 3u, 0.625f);
    xPair[4] = dxrNrcLookupHashLevel(gInfer, pHash, 4u, 0.3125f);
    xPair[5] = dxrNrcLookupHashLevel(gInfer, pHash, 5u, 0.15625f);
    xPair[6] = worldN.xy;
    xPair[7] = float2(worldN.z, max(dot(worldN, uDxrSunDirAndMaxDist.xyz), 0.0f));

    // Layer 0 (16 -> 32, LeakyReLU 0.05) with compact 16-byte Load4 bias & weight vectorization.
    float2 h0[16];
    [loop]
    for (uint g0 = 0u; g0 < 4u; ++g0)
    {
        const uint4 b0v = gInfer.Load4((256u + g0 * 4u) << 2u);
        [unroll]
        for (uint k0 = 0u; k0 < 4u; ++k0)
        {
            const uint p = g0 * 4u + k0;
            const uint b0Raw = (k0 == 0u) ? b0v.x : ((k0 == 1u) ? b0v.y : ((k0 == 2u) ? b0v.z : b0v.w));
            const float2 b0 = dxrNrcUnpackHalf2(b0Raw);
            const uint row0 = p * 16u;
            const uint row1 = row0 + 8u;
            const float a0 = b0.x
                + dxrNrcDot4Pairs(gInfer.Load4((row0 + 0u) << 2u), xPair[0], xPair[1], xPair[2], xPair[3])
                + dxrNrcDot4Pairs(gInfer.Load4((row0 + 4u) << 2u), xPair[4], xPair[5], xPair[6], xPair[7]);
            const float a1 = b0.y
                + dxrNrcDot4Pairs(gInfer.Load4((row1 + 0u) << 2u), xPair[0], xPair[1], xPair[2], xPair[3])
                + dxrNrcDot4Pairs(gInfer.Load4((row1 + 4u) << 2u), xPair[4], xPair[5], xPair[6], xPair[7]);
            h0[p] = float2((a0 > 0.0f) ? a0 : (0.05f * a0), (a1 > 0.0f) ? a1 : (0.05f * a1));
        }
    }

    // Streaming Layer 1 -> Layer 2 (32 -> 32 -> 3) with compact 16-byte Load4 bias & W2 vectorization.
    const uint4 b2v = gInfer.Load4(896u << 2u);
    const float2 b20 = dxrNrcUnpackHalf2(b2v.x);
    const float2 b21 = dxrNrcUnpackHalf2(b2v.y);
    const float2 b22 = dxrNrcUnpackHalf2(b2v.z);
    float3 zOut = wantTotal ? float3(b21.y, b22.x, b22.y) : float3(b20.x, b20.y, b21.x);
    const uint w2RowBase = wantTotal ? (800u + 48u) : 800u;

    [loop]
    for (uint g1 = 0u; g1 < 4u; ++g1)
    {
        const uint4 b1v = gInfer.Load4((784u + g1 * 4u) << 2u);
        const uint4 w2x = gInfer.Load4((w2RowBase +  0u + g1 * 4u) << 2u);
        const uint4 w2y = gInfer.Load4((w2RowBase + 16u + g1 * 4u) << 2u);
        const uint4 w2z = gInfer.Load4((w2RowBase + 32u + g1 * 4u) << 2u);
        [unroll]
        for (uint k1 = 0u; k1 < 4u; ++k1)
        {
            const uint p1 = g1 * 4u + k1;
            const uint b1Raw  = (k1 == 0u) ? b1v.x : ((k1 == 1u) ? b1v.y : ((k1 == 2u) ? b1v.z : b1v.w));
            const uint w2xRaw = (k1 == 0u) ? w2x.x : ((k1 == 1u) ? w2x.y : ((k1 == 2u) ? w2x.z : w2x.w));
            const uint w2yRaw = (k1 == 0u) ? w2y.x : ((k1 == 1u) ? w2y.y : ((k1 == 2u) ? w2y.z : w2y.w));
            const uint w2zRaw = (k1 == 0u) ? w2z.x : ((k1 == 1u) ? w2z.y : ((k1 == 2u) ? w2z.z : w2z.w));
            const float2 b1 = dxrNrcUnpackHalf2(b1Raw);
            const uint row0 = 272u + p1 * 32u;
            const uint row1 = row0 + 16u;
            const float a0 = b1.x
                + dxrNrcDot4Pairs(gInfer.Load4((row0 +  0u) << 2u), h0[0],  h0[1],  h0[2],  h0[3])
                + dxrNrcDot4Pairs(gInfer.Load4((row0 +  4u) << 2u), h0[4],  h0[5],  h0[6],  h0[7])
                + dxrNrcDot4Pairs(gInfer.Load4((row0 +  8u) << 2u), h0[8],  h0[9],  h0[10], h0[11])
                + dxrNrcDot4Pairs(gInfer.Load4((row0 + 12u) << 2u), h0[12], h0[13], h0[14], h0[15]);
            const float a1 = b1.y
                + dxrNrcDot4Pairs(gInfer.Load4((row1 +  0u) << 2u), h0[0],  h0[1],  h0[2],  h0[3])
                + dxrNrcDot4Pairs(gInfer.Load4((row1 +  4u) << 2u), h0[4],  h0[5],  h0[6],  h0[7])
                + dxrNrcDot4Pairs(gInfer.Load4((row1 +  8u) << 2u), h0[8],  h0[9],  h0[10], h0[11])
                + dxrNrcDot4Pairs(gInfer.Load4((row1 + 12u) << 2u), h0[12], h0[13], h0[14], h0[15]);
            const float2 h1p = float2((a0 > 0.0f) ? a0 : (0.05f * a0), (a1 > 0.0f) ? a1 : (0.05f * a1));
            zOut.x += dot(dxrNrcUnpackHalf2(w2xRaw), h1p);
            zOut.y += dot(dxrNrcUnpackHalf2(w2yRaw), h1p);
            zOut.z += dot(dxrNrcUnpackHalf2(w2zRaw), h1p);
        }
    }

    // Smooth-ReLU: strictly positive, smooth gradient, linear at HDR, never overflows like exp().
    const float3 outRgb = 0.5f * (zOut + sqrt(zOut * zOut + 1e-4f));
    const float maxCap = wantTotal ? 6.0f : 4.0f;
    return all(isfinite(outRgb))
        ? clamp(outRgb, float3(0.0f, 0.0f, 0.0f), float3(maxCap, maxCap, maxCap))
        : float3(0.0f, 0.0f, 0.0f);
}

void dxrNrcAppendSample(float3 worldPos, float3 worldN, float3 targetIndirect, float3 targetTotal)
{
    const uint maxSamples = min(uDxrRadCacheParams.x, 16384u);
    if (maxSamples == 0u ||
        (uDxrRadCacheParams.z & 128u) == 0u ||
        !all(isfinite(worldPos)) || !all(isfinite(worldN)) ||
        !all(isfinite(targetIndirect)) || !all(isfinite(targetTotal)))
    {
        return;
    }
    RWStructuredBuffer<uint4> gSamples = ResourceDescriptorHeap[uSrvHeapFrameBase + 8248u];
    uint sIdx = 0u;
    InterlockedAdd(gSamples[0].x, 1u, sIdx);
    if (sIdx >= maxSamples)
    {
        return;
    }
    const float3 sInd = clamp(targetIndirect, float3(0.0f, 0.0f, 0.0f), float3(4.0f, 4.0f, 4.0f));
    const float3 sTot = clamp(targetTotal, float3(0.0f, 0.0f, 0.0f), float3(6.0f, 6.0f, 6.0f));
    gSamples[1u + sIdx * 2u] = uint4(asuint(worldPos.x), asuint(worldPos.y), asuint(worldPos.z), dxrNrcPackOctN32(worldN));
    gSamples[2u + sIdx * 2u] = uint4(
        dxrNrcPackHalf2(sInd.r, sInd.g),
        dxrNrcPackHalf2(sInd.b, sTot.r),
        dxrNrcPackHalf2(sTot.g, sTot.b),
        1u);
}
)") + std::string(R"(

#ifdef FIREDODO_DXR_ENABLE_SER
// Wildfire Phase 3B (DXR 1.2 Hardware SER): Minimal 12-byte payload for alpha-cutout AnyHit.
// Hardware OMM triangles in OPAQUE/TRANSPARENT state bypass AHDxrSerAlphaTest completely.
struct [raypayload] DxrSerPayload
{
    float stochU   : read(anyhit) : write(caller);
    uint  steps    : read(anyhit) : write(caller, anyhit);
    uint  maxSteps : read(anyhit) : write(caller);
};

[shader("anyhit")]
void AHDxrSerAlphaTest(inout DxrSerPayload p, in BuiltInTriangleIntersectionAttributes attr)
{
    if (p.steps >= p.maxSteps)
    {
        return;
    }
    p.steps += 1u;
    if (!evaluateDxrCandidateAlphaPassed(
            InstanceID(),
            PrimitiveIndex(),
            attr.barycentrics,
            ObjectToWorld3x4(),
            (p.stochU < 0.0f) ? 0.5f : frac(p.stochU + float(p.steps) * 0.61803399f)))
    {
        IgnoreHit();
    }
}

[shader("closesthit")]
void CHDxrSerNoOp(inout DxrSerPayload p, in BuiltInTriangleIntersectionAttributes attr)
{
}

[shader("miss")]
void MissDxrSerNoOp(inout DxrSerPayload p)
{
}

bool dxrTraceShadedHit(
    RayDesc ray,
    uint rayFlags,
    uint instanceMask,
    uint maxAlphaSteps,
    float stochU,
    out uint outInstId,
    out uint outPrimIdx,
    out float outRayT,
    out float2 outBary,
    out float3x4 outO2W)
{
    outInstId = 0u;
    outPrimIdx = 0u;
    outRayT = ray.TMax;
    outBary = float2(0.0f, 0.0f);
    outO2W = (float3x4)0;

    DxrSerPayload payload;
    payload.stochU = stochU;
    payload.steps = 0u;
    payload.maxSteps = maxAlphaSteps;

    dx::HitObject hit = dx::HitObject::TraceRay(
        gSceneTlas, rayFlags, instanceMask, 0u, 0u, 0u, ray, payload);

    uint coherenceHint = 0u;
    if (hit.IsHit())
    {
        const uint hInst = hit.GetInstanceID();
        uint texBucket = 0u;
        uint matBits = 0u;
        if (hInst < uInstanceCount)
        {
            texBucket = gInstanceMeta[hInst].baseColorHeapIdx & 0x7Fu;
            matBits = gInstanceMeta[hInst].materialFlags & 3u;
        }
        coherenceHint = (1u << 9u) | (texBucket << 2u) | matBits;
    }
    dx::MaybeReorderThread(hit, coherenceHint, 10u);

    if (hit.IsHit())
    {
        BuiltInTriangleIntersectionAttributes attr;
        hit.GetAttributes(attr);
        outInstId = hit.GetInstanceID();
        outPrimIdx = hit.GetPrimitiveIndex();
        outRayT = hit.GetRayTCurrent();
        outBary = attr.barycentrics;
        outO2W = hit.GetObjectToWorld3x4();
        return true;
    }
    return false;
}
#else
bool dxrTraceShadedHit(
    RayDesc ray,
    uint rayFlags,
    uint instanceMask,
    uint maxAlphaSteps,
    float stochU,
    out uint outInstId,
    out uint outPrimIdx,
    out float outRayT,
    out float2 outBary,
    out float3x4 outO2W)
{
    outInstId = 0u;
    outPrimIdx = 0u;
    outRayT = ray.TMax;
    outBary = float2(0.0f, 0.0f);
    outO2W = (float3x4)0;

    FIREDODO_RAYQUERY rq;
    rq.TraceRayInline(gSceneTlas, rayFlags, instanceMask, ray);
    uint steps = 0u;
    // Phase 1 (F10): Match SER AHDxrSerAlphaTest — after maxAlphaSteps, commit without alpha test
    // and continue calling Proceed() so closer opaque triangles still win instead of leaking sky/light.
    while (rq.Proceed())
    {
        if (rq.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE)
        {
            if (steps >= maxAlphaSteps)
            {
                rq.CommitNonOpaqueTriangleHit();
                continue;
            }
            ++steps;
            if (evaluateDxrCandidateAlphaPassed(
                    rq.CandidateInstanceID(),
                    rq.CandidatePrimitiveIndex(),
                    rq.CandidateTriangleBarycentrics(),
                    rq.CandidateObjectToWorld3x4(),
                    (stochU < 0.0f) ? 0.5f : frac(stochU + float(steps) * 0.61803399f)))
            {
                rq.CommitNonOpaqueTriangleHit();
            }
        }
    }
    if (rq.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
    {
        outInstId = rq.CommittedInstanceID();
        outPrimIdx = rq.CommittedPrimitiveIndex();
        outRayT = rq.CommittedRayT();
        outBary = rq.CommittedTriangleBarycentrics();
        outO2W = rq.CommittedObjectToWorld3x4();
        return true;
    }
    return false;
}
#endif
)") + std::string(R"(
// Light in the air in front of the camera. CSDxrAirLightMain, at the end of this text, fills a grid with it for
// surfaces one can see through. The rays from solid surfaces look into the grid of the last frame as well.
static const uint3 kAirCells = uint3(64u, 36u, 48u);
static const float kAirNear = 0.25f;
static const float kAirFar = 96.0f;
// The pages of a cell: 0-2 light that bounces here (red, green, blue), 3-5 light of the lamps, 6-8 light of the
// lamps with nothing in its way, 9 x = how much the cell knows, y = how far its light is below the least that an
// avatar gets, z = how dark it is around (dxrDarkSteps), w = how open the sky is above (dxrSkyOpen, also at night). A
// light is stored as its mean over all directions and, in
// yzw, the way it leans. Everything is multiplied by how much the cell knows, so that empty cells do not darken
// their neighbours.
static const uint kAirPages = 10u;

float dxrAirPlaceOf(float depth)
{
    return saturate(log2(max(depth, kAirNear) / kAirNear) / log2(kAirFar / kAirNear));
}

// Where most of the light at a place comes from. Every other ray goes about there, so that a few rays find a small
// window or a bright screen often enough to give a steady light.
struct DxrAirGuide
{
    float3 dir;
    float3 side;
    float3 up;
    float power; // the higher, the closer to dir
    float share; // of the rays, 0 while the cell knows too little
};

DxrAirGuide dxrAirGuideFrom(float4 red, float4 green, float4 blue, float howMuch)
{
    const float3 lw = float3(0.2126f, 0.7152f, 0.0722f);
    const float3 lean = red.yzw * lw.x + green.yzw * lw.y + blue.yzw * lw.z;
    const float len = length(lean);
    const float oneSided = min(len / max(dot(float3(red.x, green.x, blue.x), lw), 1e-7f), 0.92f);
    DxrAirGuide g;
    g.share = (howMuch > 0.05f && len > 1e-7f) ? 0.5f : 0.0f;
    g.power = 4.0f * oneSided / (1.0f - oneSided); // twice as narrow as the light seems: windows hide in even light
    g.dir = (g.share > 0.0f) ? (lean / len) : float3(0.0f, 0.0f, 1.0f);
    g.side = normalize(cross(g.dir, (abs(g.dir.z) < 0.7f) ? float3(0.0f, 0.0f, 1.0f) : float3(1.0f, 0.0f, 0.0f)));
    g.up = cross(g.side, g.dir);
    return g;
}

// xi picks a direction: anywhere alike, or about where the guide points.
float3 dxrAirRayDir(DxrAirGuide g, bool guided, float2 xi)
{
    const float z = guided ? (2.0f * pow(max(1.0f - xi.x, 1e-6f), 1.0f / (g.power + 1.0f)) - 1.0f) : (1.0f - 2.0f * xi.x);
    const float ring = sqrt(max(1.0f - z * z, 0.0f));
    const float phi = 6.2831853f * xi.y;
    const float3 d = float3(ring * cos(phi), ring * sin(phi), z);
    return guided ? (g.side * d.x + g.up * d.y + g.dir * d.z) : d;
}

)") + std::string(R"(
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
)") + std::string(R"(
// The ambient light of the raster on a surface that faces n. The room light measures against it.
float3 dxrRasterAmbient(float3 n, SamplerState sClamp)
{
    const float3 flat = max(uDxrSkyAmbientAndMode.rgb, float3(0.0f, 0.0f, 0.0f));
    const float probeScale = uDxrSoftShadowParams.w;
    if (uDxrSkyAmbientAndMode.w > 0.5f || probeScale < 0.0f)
    {
        return flat;
    }
    TextureCube<float4> irrProbe = ResourceDescriptorHeap[uSrvHeapFrameBase + 8205u];
    const float3 probe = max(irrProbe.SampleLevel(sClamp, n, 0.0f).rgb * probeScale, float3(0.0f, 0.0f, 0.0f));
    return (uDxrSkyTintAndValid.w > 0.5f) ? lerp(flat, probe, saturate(probeScale)) : probe;
}

// How dark it is around, seen from a ray that meets this light: how many times the ambient light is halved. Lamps
// and glowing screens give numbers below 0. A ray that sees the sky counts as 0.
float dxrDarkSteps(float3 light, float ambientLuma)
{
    const float luma = dot(light, float3(0.2126f, 0.7152f, 0.0722f));
    return clamp(log2(max(ambientLuma, 1e-6f) / max(luma, 1e-6f)), -2.0f, 10.0f);
}

float4 dxrAirPage(uint page, float3 at)
{
    Texture3D<float4> grid = ResourceDescriptorHeap[uSrvHeapFrameBase + uint(uDxrAirLight.y + 0.5f)];
    SamplerState sClamp = SamplerDescriptorHeap[min(uSrvHeapFrameBase >> 15u, 2u) * 16u + 8u];
    return grid.SampleLevel(sClamp, float3(at.xy, (float(page) + at.z) / float(kAirPages)), 0.0f);
}

// Where the air next to a place lies in the grid of the last frame. side: the way out into the open, such as the
// normal of a surface. False where that grid knows nothing, for example behind the camera. Beyond its far end the
// last cell on the same line of sight will do.
bool dxrAirFind(float3 pos, float3 side, out float3 at, out float4 known)
{
    at = float3(0.5f, 0.5f, 0.5f);
    known = float4(0.0f, 0.0f, 0.0f, 0.0f);
    const float4 p = float4(pos - uDxrCameraOriginAndRoughCut.xyz, 1.0f);
    const float depth = dot(uDxrAirOldRow[2], p);
    if (uDxrAirLight.x < 0.5f || depth <= 0.05f)
    {
        return false;
    }
    at.xy = 0.5f + 0.5f * float2(dot(uDxrAirOldRow[0], p), -dot(uDxrAirOldRow[1], p)) / depth;
    // Half a cell out into the open, because what lies behind a surface does not count.
    const float halfCell = 0.5f / float(kAirCells.z);
    const float outward = dot(side, p.xyz) * rsqrt(max(dot(p.xyz, p.xyz), 1e-8f));
    at.z = clamp(dxrAirPlaceOf(depth) + halfCell * outward, halfCell, 1.0f - halfCell);
    if (any(abs(at.xy - 0.5f) > 0.8f)) // just outside the view the nearest cell will do
    {
        return false;
    }
    known = dxrAirPage(9u, at);
    return known.x > 0.05f;
}

DxrAirGuide dxrAirGuideAt(float3 pos, float3 side)
{
    float3 at;
    float4 known;
    if (!dxrAirFind(pos, side, at, known))
    {
        return (DxrAirGuide)0;
    }
    return dxrAirGuideFrom(dxrAirPage(0u, at), dxrAirPage(1u, at), dxrAirPage(2u, at), known.x);
}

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

// The bounced light in the air next to a place, on a surface that faces n. a: how light it is around, as a share
// of the ambient light, and 0 where the grid knows nothing.
float4 dxrAirLightOn(float3 pos, float3 side, float3 n)
{
    float3 at;
    float4 known;
    float4 light = float4(0.0f, 0.0f, 0.0f, 0.0f);
    if (dxrAirFind(pos, side, at, known))
    {
        light.r = firedodoAirLightFacing(dxrAirPage(0u, at) / known.x, n);
        light.g = firedodoAirLightFacing(dxrAirPage(1u, at) / known.x, n);
        light.b = firedodoAirLightFacing(dxrAirPage(2u, at) / known.x, n);
        light.a = exp2(-known.z / known.x);
    }
    return light;
}

// How far the way from one place to another stays in the view of the old grid, as a share of its length.
float dxrAirReach(float3 from, float3 to)
{
    const float4 a = float4(from - uDxrCameraOriginAndRoughCut.xyz, 1.0f);
    const float4 b = float4(to - uDxrCameraOriginAndRoughCut.xyz, 1.0f);
    const float2 clipA = float2(dot(uDxrAirOldRow[0], a), dot(uDxrAirOldRow[1], a));
    const float2 clipB = float2(dot(uDxrAirOldRow[0], b), dot(uDxrAirOldRow[1], b));
    // Room to each of the four sides of the view, below 0 outside of it.
    const float4 roomA = dot(uDxrAirOldRow[2], a) + float4(clipA, -clipA);
    const float4 roomB = dot(uDxrAirOldRow[2], b) + float4(clipB, -clipB);
    const float4 share = saturate(roomA / max(roomA - roomB, 1e-6f));
    const float4 cut = float4(
        (roomB.x < 0.0f) ? share.x : 1.0f, (roomB.y < 0.0f) ? share.y : 1.0f,
        (roomB.z < 0.0f) ? share.z : 1.0f, (roomB.w < 0.0f) ? share.w : 1.0f);
    return min(min(cut.x, cut.y), min(cut.z, cut.w));
}

// The light that a surface met by a ray gets after more than one bounce, where there is no light cache to ask:
// what the grid knows of the air there. Where the ray has left the view by then, the last place in the view has to
// do, so there is no edge between the two. If that fails it is the place the ray came from, and at last the sky.
float3 dxrLaterLight(float3 pos, float3 n, float3 from, SamplerState sClamp)
{
    if (uDxrHitLight.z > 0.0f)
    {
        const float3 onward = normalize(pos - from);
        const float reach = dxrAirReach(from, pos);
        float4 known = dxrAirLightOn(lerp(from, pos, reach), lerp(onward, n, reach), n);
        if (known.a <= 0.0f)
        {
            known = dxrAirLightOn(from, onward, n);
        }
        if (known.a > 0.0f)
        {
            return known.rgb;
        }
    }
    return dxrEvalSkyEnvironmentIrradiance(n, sClamp, 1.5f);
}

// The direction of a bounce ray, and how much its light counts. anywhere: a direction spread by the cosine around
// n. Where most of the light comes from one side, every other ray is aimed there, because in a room few rays would
// find the window otherwise. What they bring counts for less in return, so the mean stays the same.
float3 dxrAimBounce(DxrAirGuide guide, float3 n, float3 anywhere, bool aim, float2 xi, out float weight)
{
    weight = 1.0f;
    if (guide.share <= 0.0f)
    {
        return anywhere;
    }
    float3 dir = anywhere;
    if (aim)
    {
        dir = dxrAirRayDir(guide, true, xi);
        dir -= n * (2.0f * min(dot(dir, n), 0.0f)); // folded out of the surface
    }
    const float cosine = max(dot(dir, n), 1e-3f);
    const float3 folded = dir - n * (2.0f * cosine);
    const float aimed = (guide.power + 1.0f) * 0.25f * (
        pow(saturate(0.5f + 0.5f * dot(dir, guide.dir)), guide.power) +
        pow(saturate(0.5f + 0.5f * dot(folded, guide.dir)), guide.power));
    weight = 1.0f / (1.0f - guide.share + guide.share * aimed / cosine);
    return dir;
}
)") + std::string(R"(
// Fullbright surfaces are drawn in their own colour, without any light on them.
bool dxrHitIsSelfLit(uint instId, uint primIdx)
{
    return (instId < uInstanceCount) &&
        ((gInstanceMeta[resolveDxrHitMetaIndex(instId, primIdx)].materialFlags & 1048576u) != 0u);
}

// The light a fullbright surface sends out is the colour the eye sees. The cap keeps a white wall from
// flooding a dark club.
float3 dxrSelfLitRadiance(float3 linColor)
{
    const float3 c = max(linColor, float3(0.0f, 0.0f, 0.0f));
    const float peak = max(c.r, max(c.g, c.b));
    return c * (uDxrHitLight.x * ((peak > 0.75f) ? (0.75f / peak) : 1.0f));
}

// Distance already makes a light source look smaller, so few rays hit it and it gives less light. This extra
// fade only keeps small signs far away from sparkling. A room keeps most of the light of its own LED wall.
float dxrGlowReachFade(float dist)
{
    return rcp(1.0f + 0.02f * dist * dist);
}

// Stand-in lamps (slot 8197) light the surroundings of glowing signs, so a bounce ray that hits such a sign
// must not add that light again. A whole LED wall or a glowing floor has no stand-in and keeps all its light,
// and so does a sign that is too far away for its stand-in to reach.
float dxrGlowShareLeftForBounce(float3 glowPos, float3 receiverPos, float bounceDist)
{
    StructuredBuffer<DxrGpuEmissiveLight> gStandIns = ResourceDescriptorHeap[uSrvHeapFrameBase + 8197u];
    const uint count = min(uint(uDxrWaterParams.w + 0.5f), 32u);
    const float3 glowRel = glowPos - uDxrCameraOriginAndRoughCut.xyz;
    const float3 recvRel = receiverPos - uDxrCameraOriginAndRoughCut.xyz;
    float covered = 0.0f;
    [loop]
    for (uint i = 0u; i < count; ++i)
    {
        const DxrGpuEmissiveLight em = gStandIns[i];
        const float reach = em.posCamRelAndRadius.w;
        // Glowing parts closer than 0.85 m to each other share one stand-in.
        const float body = em.colorAndClearance.w + 0.85f;
        const float3 toGlow = glowRel - em.posCamRelAndRadius.xyz;
        if (reach <= 1e-3f || dot(toGlow, toGlow) > body * body)
        {
            continue;
        }
        const float3 toRecv = recvRel - em.posCamRelAndRadius.xyz;
        const float window = saturate(1.0f - dot(toRecv, toRecv) * rcp(reach * reach));
        covered = max(covered, window * window);
    }
    const float standInShare = 0.85f - 0.75f * (1.0f - smoothstep(0.8f, 2.4f, bounceDist));
    return 1.0f - covered * standInShare;
}

// How much of the sun reaches a point, 1 for all of it. In a mirror, leaves, lace and glass are judged as in the
// direct view, so their shadows have the same shape there and are free of noise. Bounced light takes them coarsely.
float dxrSunReaches(float3 origin, float3 sunDir, float maxDist, uint maxAlphaSteps, bool seenInMirror)
{
    RayDesc ray;
    ray.Origin = origin;
    ray.Direction = sunDir;
    ray.TMin = 0.010f;
    ray.TMax = maxDist;
    FIREDODO_RAYQUERY rq;
    rq.TraceRayInline(
        gSceneTlas,
        RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | (seenInMirror ? RAY_FLAG_NONE : FIREDODO_RAY_FLAG_SEC_OMM),
        0x02u,
        ray);
    const uint maxEmptySkips = seenInMirror ? 160u : 48u;
    float open = 1.0f;
    uint steps = 0u;
    uint emptySkips = 0u;
    while (rq.Proceed() && steps < maxAlphaSteps)
    {
        if (rq.CandidateType() != CANDIDATE_NON_OPAQUE_TRIANGLE)
        {
            ++steps;
            continue;
        }
        const float candT = max(rq.CandidateTriangleRayT(), 0.25f);
        const float shMipLod = clamp(log2(max(candT * 0.14f, 1.0f)), 0.25f, 1.25f);
        const float cov = evaluateDxrCandidateAlphaCoverage(
            rq.CandidateInstanceID(),
            rq.CandidatePrimitiveIndex(),
            rq.CandidateTriangleBarycentrics(),
            shMipLod);
        if (cov <= 0.01f && emptySkips < maxEmptySkips)
        {
            ++emptySkips;
            continue;
        }
        ++steps;
        open *= (cov >= 0.98f) ? 0.0f : (1.0f - cov);
        if (open <= 0.02f)
        {
            rq.Abort();
            return 0.0f;
        }
    }
    return (rq.CommittedStatus() == COMMITTED_TRIANGLE_HIT) ? 0.0f : saturate(open);
}

// Rays in fixed directions around the normal n. Mirrors skip the denoiser, so random rays would boil in them.
//   x: how much of the sky the point can see, judged by buildings and terrain alone (1 when not asked for)
//   y: how open it is close by. It darkens the floor under shoes, as ambient occlusion does in the direct view.
float2 dxrOpennessAroundPoint(float3 pos, float3 n, bool wantSky, bool wantNear)
{
    const float nearReach = 0.8f;
    const float3 upRef = (abs(n.z) < 0.999f) ? float3(0.0f, 0.0f, 1.0f) : float3(1.0f, 0.0f, 0.0f);
    const float3 t = normalize(cross(upRef, n));
    const float3 b = cross(n, t);
    float closed = 0.0f;
    float blocked = 0.0f;
    const uint rayCount = (wantNear ? 4u : 0u) + (wantSky ? 3u : 0u);
    [loop]
    for (uint i = 0u; i < rayCount; ++i)
    {
        const bool nearRay = wantNear && (i < 4u);
        const float a = nearRay
            ? ((float(i) + 0.5f) * 1.5707963f)
            : ((float(i & 3u) + 0.25f) * 2.0943951f);
        RayDesc ray;
        ray.Origin = pos + n * 0.02f;
        ray.Direction = normalize(n + (t * cos(a) + b * sin(a)) * 0.85f + float3(0.0f, 0.0f, nearRay ? 0.0f : 0.45f));
        ray.TMin = nearRay ? 0.005f : 0.10f;
        ray.TMax = nearRay ? nearReach : 48.0f;
        FIREDODO_RAYQUERY rq;
        rq.TraceRayInline(
            gSceneTlas,
            RAY_FLAG_CULL_NON_OPAQUE | (nearRay ? RAY_FLAG_NONE : RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH),
            nearRay ? 0x02u : 0x08u,
            ray);
        rq.Proceed();
        if (rq.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
        {
            const float nearness = saturate(1.0f - rq.CommittedRayT() * rcp(nearReach));
            closed += nearRay ? (nearness * nearness) : 0.0f;
            blocked += nearRay ? 0.0f : 1.0f;
        }
    }
    return float2(1.0f - blocked * (1.0f / 3.0f), 1.0f - closed * (0.70f * 0.25f));
}

// Avatars keep a share of the sky light where the bounced light is weak, or they turn into black cut-outs in
// the shadow of a building, an awning or a tree. The share is large under open sky and small in a closed room,
// where the room light does this job when it is on.
float dxrAvatarFillShare(bool hitOwnBody, float skyOpen)
{
    const float rigDaySun = saturate(max(uDxrIndirectParams.y, max(uDxrIndirectParams.z, uDxrIndirectParams.w)) * 4.0f);
    const float outdoorFloorScale = lerp(hitOwnBody ? 0.30f : 0.18f, hitOwnBody ? 0.78f : 0.64f, rigDaySun);
    const float indoorFloorScale  = lerp(hitOwnBody ? 0.16f : 0.08f, hitOwnBody ? 0.34f : 0.24f, rigDaySun);
    return lerp(indoorFloorScale * saturate(1.0f - 2.0f * uDxrHitLight.z), outdoorFloorScale, skyOpen);
}

bool dxrSunIsUp()
{
    return saturate(max(uDxrIndirectParams.y, max(uDxrIndirectParams.z, uDxrIndirectParams.w)) * 4.0f) > 0.20f;
}

// 1 where nothing solid is above, 0 in a closed room. n: the side to look out from. fromTheSide: a roof with open sides
// counts as partly open, 0.78.
float dxrSkyOpen(float3 pos, float3 n, bool fromTheSide)
{
    RayDesc rigSkyRay;
    rigSkyRay.Origin = pos + n * 0.05f + float3(0.0f, 0.0f, 0.10f);
    rigSkyRay.Direction = normalize(float3(n.x * 0.25f, n.y * 0.25f, 1.0f));
    rigSkyRay.TMin = 0.20f;
    rigSkyRay.TMax = 28.0f;
    FIREDODO_RAYQUERY rqRigSky;
    // InstanceMask 0x08u matches ONLY static world/architecture BLASes so rigged avatar
    // hats/hair/clothing/limbs never self-occlude the upward sky-visibility test indoors.
    rqRigSky.TraceRayInline(
        gSceneTlas,
        RAY_FLAG_CULL_NON_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH,
        0x08u,
        rigSkyRay);
    rqRigSky.Proceed();
    float openAbove = (rqRigSky.CommittedStatus() == COMMITTED_TRIANGLE_HIT) ? 0.0f : 1.0f;
    if (openAbove < 0.5f && fromTheSide)
    {
        // Secondary 45-degree outward hemisphere ray distinguishes open-sided pergolas, porches,
        // and awnings from closed indoor rooms.
        RayDesc rigSideRay;
        rigSideRay.Origin = pos + n * 0.06f + float3(0.0f, 0.0f, 0.08f);
        rigSideRay.Direction = normalize(float3(n.x, n.y, 0.85f));
        rigSideRay.TMin = 0.20f;
        rigSideRay.TMax = 28.0f;
        FIREDODO_RAYQUERY rqRigSide;
        rqRigSide.TraceRayInline(
            gSceneTlas,
            RAY_FLAG_CULL_NON_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH,
            0x08u,
            rigSideRay);
        rqRigSide.Proceed();
        if (rqRigSide.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
        {
            openAbove = 0.78f;
        }
    }
    return openAbove;
}

// For the light that avatars get at least. The ray to the side only by day, so that dark night clubs stay dark.
float dxrSkyOpenAbove(float3 pos, float3 n)
{
    return dxrSkyOpen(pos, n, dxrSunIsUp());
}

float3 dxrAvatarFillLight(float3 light, float3 pos, float3 n, bool hitOwnBody, SamplerState sClamp)
{
    const float3 fill = dxrEvalSkyEnvironmentIrradiance(normalize(n + float3(0.0f, 0.0f, 0.45f)), sClamp, 2.2f);
    if (all(light >= fill * dxrAvatarFillShare(hitOwnBody, 1.0f)))
    {
        return light;
    }
    return max(light, fill * dxrAvatarFillShare(hitOwnBody, dxrSkyOpenAbove(pos, n)));
}

// Hardware-trilinear pure bounced light for reflected surfaces, independent of the Room Light slider.
// Avoids subtracting sharp per-pixel direct light from coarse world-space voxels (which causes bright
// square halos around spotlights and visible voxel blocks in close-up mirrors).
float4 dxrAirLightForReflectedPoint(float3 pos, float3 n, float3 from, out float outReach)
{
    outReach = 0.0f;
    if (uDxrAirLight.x < 0.5f)
    {
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    }
    const float3 delta = pos - from;
    const float distSq = dot(delta, delta);
    const float3 onward = (distSq > 1e-8f) ? (delta * rsqrt(distSq)) : n;
    outReach = dxrAirReach(from, pos);
    float4 airVal = dxrAirLightOn(lerp(from, pos, outReach), lerp(onward, n, outReach), n);
    if (airVal.a <= 0.0f)
    {
        airVal = dxrAirLightOn(from, onward, n);
    }
    return airVal;
}

// Light that reaches a point without coming straight from the sun or a lamp. Sun and shade get the same:
// if shade got more, the shadows in a mirror would fill themselves in. The light cache has learned what the
// walls around the point let through. Until it has, the open share of the sky decides.
// from: the surface that mirrors the point. A dark room is raised in there as it is around that surface.
float3 dxrIndirectLightAtReflectedPoint(
    float3 pos, float3 n, float3 from, float3 directLight, bool closeUp, SamplerState sClamp)
{
    const float3 skyLight = dxrEvalSkyEnvironmentIrradiance(n, sClamp, 2.0f);
    float3 learned = float3(0.0f, 0.0f, 0.0f);
    float trust = 0.0f;
    float airReach = 0.0f;
    const bool ptFullMode = (uDxrRadCacheParams.z & 32u) != 0u;
    const bool nrcMode = (uDxrRadCacheParams.z & 128u) != 0u;
    // Non-mirror glossy reflections and mirror alpha overlays (!closeUp) prefer the hardware-trilinear
    // 3D AirLight grid whenever the hit lies inside the frustum (airReach >= 0.90), skipping a full
    // per-pixel NRC MLP evaluation while close-up mirrors and behind-camera hits keep full NRC inference.
    const float4 airRefl = (!closeUp || !nrcMode || uDxrHitLight.z > 0.0f)
        ? dxrAirLightForReflectedPoint(pos, n, from, airReach)
        : float4(0.0f, 0.0f, 0.0f, 0.0f);
    if (!closeUp && airRefl.a > 0.0f && airReach >= 0.90f)
    {
        learned = airRefl.rgb;
        trust = 1.0f;
    }
    else if (nrcMode)
    {
        trust = saturate((float(uDxrRadCacheParams.y) - 2.0f) * (1.0f / 14.0f));
        if (trust > 0.01f)
        {
            learned = dxrNrcInfer(pos, n, false);
        }
    }
    else if (airRefl.a > 0.0f)
    {
        // Hardware-trilinear pure bounced light from the air-light grid: zero voxel blocks, zero spotlight
        // subtraction halos, and captures emissive LED strips / bounced room light even when Room Light is 0.
        learned = airRefl.rgb;
        trust = 1.0f;
    }
    // The grid of light in the air knows how dark it is around the mirror, and it stands in for the cache as well.
    const float around = (uDxrHitLight.z > 0.0f) ? airRefl.a : 0.0f;
    // Hybrid keeps all of the raster ambient light in the direct view, so what its mirrors show keeps it too.
    const bool behindCamInMirror = closeUp && ptFullMode && !nrcMode && (airRefl.a > 0.0f) && (airReach < 0.95f);
    const bool tracedSky = (ptFullMode && (trust < 0.99f) && (around <= 0.0f)) || behindCamInMirror;
    const float2 openness = (closeUp || tracedSky)
        ? dxrOpennessAroundPoint(pos, n, tracedSky, closeUp)
        : float2(1.0f, 1.0f);
    if (behindCamInMirror)
    {
        // When the reflected surface sits behind the camera (outside the air-light frustum), reconcile indoor vs
        // outdoor transitions smoothly without introducing voxel boundaries.
        if (openness.x > 0.10f)
        {
            learned = max(learned, skyLight * openness.x);
        }
        else if (airRefl.a > 0.65f)
        {
            learned *= lerp(0.50f, 1.0f, saturate(openness.x * 5.0f));
        }
    }
    float3 light = skyLight * openness.x;
    if (around > 0.0f && trust < 0.99f)
    {
        light = dxrLaterLight(pos, n, from, sClamp);
    }
    light = firedodoRoomLight(
        lerp(light, learned, trust), skyLight, (around > 0.0f) ? around : 1.0f, uDxrHitLight.z,
        firedodoRoomLightCounted(dot(skyLight, float3(0.2126f, 0.7152f, 0.0722f)), uDxrHitLight.w));
    return max(light, skyLight * uDxrHitLight.y) * openness.y;
}
)") + std::string(R"(
// The colour of a surface seen in a mirror, a glossy floor or water, by the same rules as in the direct view.
float3 dxrShadeReflectedSurface(
    uint instId,
    uint primIdx,
    float3 pos,
    float3 n,
    float3 from,
    float shadowBias,
    float3 albedo,
    float ormMetal,
    float3 emissiveTex,
    float3 sunDir,
    float maxDist,
    uint maxLights,
    uint2 px,
    uint dimSalt,
    bool closeUp,
    SamplerState sClamp)
{
    float4 extras = float4(0.0f, 0.0f, 0.0f, 0.0f);
    if ((uDxrFlags.z & 1u) != 0u && instId < uInstanceCount)
    {
        StructuredBuffer<float4> gInstanceHdrExtras = ResourceDescriptorHeap[uSrvHeapFrameBase + 8231u];
        extras = gInstanceHdrExtras[resolveDxrHitMetaIndex(instId, primIdx)];
    }
    const float3 baseRgb = max(albedo, float3(0.0f, 0.0f, 0.0f));
    const float3 emissive = max(extras.xyz, float3(0.0f, 0.0f, 0.0f)) * emissiveTex;
    if (dxrHitIsSelfLit(instId, primIdx))
    {
        return baseRgb + emissive;
    }
    const float3 sunRad = max(uDxrIndirectParams.yzw, float3(0.0f, 0.0f, 0.0f));
    const float ndl = dot(n, sunDir);
    float3 sunLight = float3(0.0f, 0.0f, 0.0f);
    if (ndl > 0.0f && max(sunRad.r, max(sunRad.g, sunRad.b)) > 1e-4f)
    {
        sunLight = sunRad * (ndl * dxrSunReaches(pos + n * shadowBias, sunDir, maxDist, closeUp ? 96u : 24u, closeUp));
    }
    if (!closeUp) { maxLights = min(maxLights, 12u); }
    const float3 lampLight = evaluateDxrPunctualLightsAtHit(pos, n, maxLights, px, uDxrFlags.w, dimSalt, true);
    float3 indirect = dxrIndirectLightAtReflectedPoint(pos, n, from, sunLight + lampLight, closeUp, sClamp);
    if (instId < uInstanceCount && gInstanceMeta[instId].vbArenaKind == 2u && (uDxrRadCacheParams.z & 32u) != 0u)
    {
        indirect = dxrAvatarFillLight(indirect, pos, n, false, sClamp);
    }
    const float metal = saturate(extras.w * ormMetal);
    const float3 diffuse = baseRgb * (1.0f - metal * 0.85f);
    // What the surface itself would mirror, here without a picture in it: a little on everything, most of it on metal.
    const float3 sheen = lerp(float3(0.04f, 0.04f, 0.04f), baseRgb * 0.85f, metal);
    return diffuse * (sunLight + lampLight) + (diffuse + sheen) * indirect + emissive;
}
)") + std::string(R"(
// Deterministic mirror base ray: skips alpha-blend overlays (kMatFlagDxrAlphaBlend = 524288u)
// so BVH traversal order can never hard-cut sheer curtains or AO decals into flickering black slabs.
bool dxrTraceMirrorOpaqueHit(
    RayDesc ray,
    uint instanceMask,
    uint maxAlphaSteps,
    out uint outInstId,
    out uint outPrimIdx,
    out float outRayT,
    out float2 outBary,
    out float3x4 outO2W,
    out float outMinAlphaOverlayT)
{
    outInstId = 0u;
    outPrimIdx = 0u;
    outRayT = ray.TMax;
    outBary = float2(0.0f, 0.0f);
    outO2W = (float3x4)0;
    outMinAlphaOverlayT = 1e30f;

    FIREDODO_RAYQUERY rq;
    rq.TraceRayInline(gSceneTlas, RAY_FLAG_NONE, instanceMask, ray);
    uint steps = 0u;
    const uint effMaxSteps = max(maxAlphaSteps, 48u);
    while (rq.Proceed())
    {
        if (rq.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE)
        {
            const uint cInst = rq.CandidateInstanceID();
            if (cInst < uInstanceCount && (gInstanceMeta[cInst].materialFlags & 524288u) != 0u)
            {
                outMinAlphaOverlayT = min(outMinAlphaOverlayT, rq.CandidateTriangleRayT());
                continue;
            }
            if (steps >= effMaxSteps)
            {
                rq.CommitNonOpaqueTriangleHit();
                continue;
            }
            ++steps;
            if (evaluateDxrCandidateAlphaPassed(
                    cInst,
                    rq.CandidatePrimitiveIndex(),
                    rq.CandidateTriangleBarycentrics(),
                    rq.CandidateObjectToWorld3x4(),
                    0.5f))
            {
                rq.CommitNonOpaqueTriangleHit();
            }
        }
    }
    if (rq.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
    {
        outInstId = rq.CommittedInstanceID();
        outPrimIdx = rq.CommittedPrimitiveIndex();
        outRayT = rq.CommittedRayT();
        outBary = rq.CommittedTriangleBarycentrics();
        outO2W = rq.CommittedObjectToWorld3x4();
        return true;
    }
    return false;
}

// Smooth, order-independent back-to-front compositing of up to 4 nearest alpha-blend overlays
// (sheer curtains, glass, avatar alpha hair/clothing, AO decals) in front of the opaque mirror reflection hit.
float3 dxrCompositeMirrorAlphaOverlays(
    RayDesc baseRay,
    float maxOverlayT,
    float3 baseColorRgb,
    float3 sunDir,
    uint vpH,
    float viewDist,
    uint2 pxCoord,
    uint maxOverlays,
    float minOverlayT = 0.0f)
{
    RayDesc blendRay = baseRay;
    blendRay.TMin = max(baseRay.TMin, minOverlayT - 0.001f);
    blendRay.TMax = max(maxOverlayT, blendRay.TMin + 0.002f);

    const uint capOverlays = clamp(maxOverlays, 1u, 4u);
    const uint maxTotalGuard = (capOverlays <= 2u) ? 64u : 160u;
    const uint maxVisGuard = (capOverlays <= 2u) ? 16u : 48u;

    float bT[4] = { 1e30f, 1e30f, 1e30f, 1e30f };
    uint bInst[4] = { 0u, 0u, 0u, 0u };
    uint bPrim[4] = { 0u, 0u, 0u, 0u };
    float2 bBary[4] = { float2(0.0f, 0.0f), float2(0.0f, 0.0f), float2(0.0f, 0.0f), float2(0.0f, 0.0f) };
    float3x4 bO2W[4] = { (float3x4)0, (float3x4)0, (float3x4)0, (float3x4)0 };
    uint bCount = 0u;

    FIREDODO_RAYQUERY rq;
    rq.TraceRayInline(gSceneTlas, RAY_FLAG_CULL_OPAQUE, 0x01u, blendRay);
    uint totalGuard = 0u;
    uint visibleGuard = 0u;
    while (rq.Proceed() && totalGuard < maxTotalGuard && visibleGuard < maxVisGuard)
    {
        if (rq.CandidateType() != CANDIDATE_NON_OPAQUE_TRIANGLE)
        {
            continue;
        }
        const uint cInst = rq.CandidateInstanceID();
        if (cInst >= uInstanceCount || (gInstanceMeta[cInst].materialFlags & 524288u) == 0u)
        {
            continue;
        }
        ++totalGuard;
        const float cT = rq.CandidateTriangleRayT();
        if (cT > maxOverlayT || (bCount == capOverlays && cT >= bT[capOverlays - 1u]))
        {
            continue;
        }
        const uint cPrim = rq.CandidatePrimitiveIndex();
        bool dup = false;
        [unroll]
        for (uint dk = 0u; dk < 4u; ++dk)
        {
            if (dk < bCount && bInst[dk] == cInst && bPrim[dk] == cPrim && abs(bT[dk] - cT) < 1e-4f)
            {
                dup = true;
            }
        }
        if (dup)
        {
            continue;
        }
        const float2 cBary = rq.CandidateTriangleBarycentrics();
        float cAlpha = 1.0f;
        float cCutoff = 0.0f;
        if (!sampleDxrCandidateAlphaAndCutoff(cInst, cPrim, cBary, 0.0f, cAlpha, cCutoff))
        {
            cAlpha = 1.0f;
        }
        if (cAlpha < 0.02f)
        {
            continue;
        }
        ++visibleGuard;
        uint insPos = (bCount < capOverlays) ? bCount : (capOverlays - 1u);
        [unroll]
        for (uint ik = 0u; ik < 4u; ++ik)
        {
            if (ik < bCount && cT < bT[ik])
            {
                insPos = ik;
                break;
            }
        }
        [unroll]
        for (int mk = 3; mk > 0; --mk)
        {
            if (uint(mk) > insPos && uint(mk) < capOverlays)
            {
                bT[mk] = bT[mk - 1];
                bInst[mk] = bInst[mk - 1];
                bPrim[mk] = bPrim[mk - 1];
                bBary[mk] = bBary[mk - 1];
                bO2W[mk] = bO2W[mk - 1];
            }
        }
        bT[insPos] = cT;
        bInst[insPos] = cInst;
        bPrim[insPos] = cPrim;
        bBary[insPos] = cBary;
        bO2W[insPos] = rq.CandidateObjectToWorld3x4();
        if (bCount < capOverlays)
        {
            ++bCount;
        }
    }

    if (bCount == 0u)
    {
        return baseColorRgb;
    }

    const uint dxrSamplerBankBase = min(uSrvHeapFrameBase >> 15u, 2u) * 16u;
    SamplerState sClampOv = SamplerDescriptorHeap[dxrSamplerBankBase + 8u];
    const float primFootOv = (2.0f / max(float(vpH), 360.0f)) * max(viewDist, 0.25f);
    float3 outRgb = baseColorRgb;

    for (int oi = int(bCount) - 1; oi >= 0; --oi)
    {
        float3 oN = float3(0.0f, 0.0f, 1.0f);
        float oRough = 0.5f;
        float oOrmMetal = 1.0f;
        float3 oEmTex = float3(1.0f, 1.0f, 1.0f);
        const float oConeW = primFootOv + max(bT[oi], 0.0f) * 0.012f;
        // Clamp overlay mip LOD <= 1.5 so thin alpha-blend strands (hair/lace/curtains) do not wash alpha to 0.
        const float oMipLod = clamp(log2(max(1.0f, oConeW * 20.0f)), 0.0f, 1.5f);
        const float4 oAlb = sampleDxrHitAlbedoAndNormal(
            bInst[oi], bPrim[oi], bBary[oi], bO2W[oi], oMipLod, oN, oRough, oOrmMetal, oEmTex);
        if (dot(oN, baseRay.Direction) > 0.0f)
        {
            oN = -oN;
        }
        const float3 oShaded = dxrShadeReflectedSurface(
            bInst[oi], bPrim[oi], baseRay.Origin + baseRay.Direction * bT[oi], oN, baseRay.Origin, 0.02f,
            oAlb.rgb, oOrmMetal, oEmTex, sunDir, baseRay.TMax, 12u, pxCoord, 3u + uint(oi), false, sClampOv);
        outRgb = lerp(outRgb, oShaded, saturate(oAlb.a));
    }
    return outRgb;
}
)") + std::string(R"(
// Wildfire #12: Physically-grounded weather wetness & snow cover on outdoor DXR secondary hits
// (reflections and indirect GI bounces) using the real static TLAS (mask 0x08u) for exact 3D roof shelter.
void dxrApplyWeatherSurface(
    uint hitInstId,
    float3 hitPosCamRel,
    float3 hitN,
    inout float3 ioAlbedo,
    inout float ioRough,
    inout float ioMetalScale)
{
    const float wet = saturate(uDxrWaterParams.z);
    const float snow = saturate(uDxrWaterFogColor.a);
    if (wet <= 0.01f && snow <= 0.01f)
    {
        return;
    }
    const float upDot = saturate(hitN.z);
    if (upDot <= 0.25f)
    {
        return;
    }
    if (hitInstId < uInstanceCount)
    {
        const FiredodoGpuInstanceMetaV1 m = gInstanceMeta[hitInstId];
        if (m.vbArenaKind == 2u || (m.materialFlags & (128u | 1073741824u)) != 0u)
        {
            return; // Keep rigged avatars & unrigged attachments free of ground snow/puddles
        }
    }
    const float hitWorldZ = ((uDxrFlags.y & 1u) != 0u)
        ? (hitPosCamRel.z + uDxrCameraOriginAndRoughCut.z)
        : hitPosCamRel.z;
    if (uDxrWaterParams.y > 0.5f && hitWorldZ < (uDxrWaterParams.x + 0.08f))
    {
        return; // Underwater surfaces do not accumulate rain wetness or snow cover
    }

    // Exact 1-ray static-architecture roof check (mask 0x08u ignores avatars/attachments)
    RayDesc roofRay;
    roofRay.Origin = hitPosCamRel + hitN * 0.06f + float3(0.0f, 0.0f, 0.04f);
    roofRay.Direction = float3(0.0f, 0.0f, 1.0f);
    roofRay.TMin = 0.08f;
    roofRay.TMax = 40.0f;
    FIREDODO_RAYQUERY rqRoof;
    rqRoof.TraceRayInline(
        gSceneTlas,
        RAY_FLAG_CULL_NON_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH,
        0x08u,
        roofRay);
    rqRoof.Proceed();
    if (rqRoof.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
    {
        return; // Sheltered indoors or beneath an opaque roof/overhang
    }

    const float snowMask = smoothstep(0.55f, 0.86f, upDot) * smoothstep(0.04f, 0.65f, snow);
    const float wetMask = wet * smoothstep(0.25f, 0.78f, upDot) * (1.0f - snowMask * 0.85f);
    if (wetMask > 0.005f)
    {
        ioAlbedo *= lerp(1.0f, 0.58f, wetMask);
        ioRough = lerp(ioRough, min(ioRough, 0.14f), wetMask * 0.85f);
    }
    if (snowMask > 0.005f)
    {
        const float3 snowAlbedoLin = float3(0.84f, 0.88f, 0.94f);
        ioAlbedo = lerp(ioAlbedo, snowAlbedoLin, snowMask * 0.92f);
        ioMetalScale *= (1.0f - snowMask * 0.90f);
        ioRough = lerp(ioRough, 0.62f, snowMask);
    }
}
)") + std::string(R"(
// ============================================================================
// Wildfire Path Tracing Phase 2: ReSTIR GI 16 B/px Reservoir Packing
// Layout (DXGI_FORMAT_R32G32B32A32_UINT):
//   x: int16 hitPosCamRel.x (1/256 m) | (int16 hitPosCamRel.y << 16)
//      [or 0x80008000u for SKY_MISS; fp16(farHitT) | 0x80010000u for FAR_HIT]
//   y: int16 hitPosCamRel.z (1/256 m; 0x8000=SKY_MISS, 0x8001=FAR_HIT) | (oct16(hitN/dir) << 16)
//   z: HDR radiance L_o packed in IEEE/DXGI RGB9E5 shared-exponent format
//   w: fp16(W) [0..15] | uint8(M) [16..23] | uint8(darkSteps in [-4..20] * 10) [24..31]
// ============================================================================
static const uint kRestirGiKindLocal = 0u;
static const uint kRestirGiKindSky   = 1u;
static const uint kRestirGiKindFar   = 2u;

struct RestirGiReservoir
{
    float3 hitPosCamRel;
    float3 hitN;       // secondary surface normal for LOCAL, unit bounceDir for SKY/FAR
    float3 radiance;   // L_o (pre-cosine, pre-bounceWeight)
    float  W;          // unbiased solid-angle contribution weight (normalized dOmega / pi)
    uint   M;          // temporal sample count (0 = invalid/untraced pixel)
    float  darkSteps;  // unweighted hemisphere darkSteps [-4..20] (includes airLight bounceWeight <= 2) for firedodoRoomLight
    uint   kind;       // 0=LOCAL, 1=SKY_MISS, 2=FAR_HIT
    float  farHitT;    // distance for FAR_HIT (>127.5m from camera)
    bool   freshThisFrame; // true only in uGiTemp when freshly traced this frame (always 0 in uGiHist)
};

uint restirGiPackInt16(float meters)
{
    const float safeM = isfinite(meters) ? clamp(meters, -127.99f, 127.99f) : 0.0f;
    const int q = clamp(int(round(safeM * 256.0f)), -32766, 32766);
    return uint(q) & 0xFFFFu;
}

float restirGiUnpackInt16(uint bits16)
{
    const int q = int(bits16 << 16u) >> 16;
    return float(q) * (1.0f / 256.0f);
}

uint restirGiPackOct16(float3 n)
{
    const float denom = max(abs(n.x) + abs(n.y) + abs(n.z), 1e-6f);
    float2 p = n.xy / denom;
    if (n.z < 0.0f)
    {
        const float2 sgn = float2(p.x >= 0.0f ? 1.0f : -1.0f, p.y >= 0.0f ? 1.0f : -1.0f);
        p = (1.0f - abs(p.yx)) * sgn;
    }
    const uint2 q = uint2(round(saturate(p * 0.5f + 0.5f) * 255.0f));
    return (q.x & 255u) | ((q.y & 255u) << 8u);
}

float3 restirGiUnpackOct16(uint packed)
{
    const float2 enc = float2(float(packed & 255u), float((packed >> 8u) & 255u)) * (1.0f / 255.0f);
    return decodeOctahedralNormal(enc);
}

uint restirGiPackRgb9e5(float3 c)
{
    const float3 safeC = float3(
        isfinite(c.r) ? clamp(c.r, 0.0f, 65408.0f) : 0.0f,
        isfinite(c.g) ? clamp(c.g, 0.0f, 65408.0f) : 0.0f,
        isfinite(c.b) ? clamp(c.b, 0.0f, 65408.0f) : 0.0f);
    const float maxC = max(safeC.r, max(safeC.g, safeC.b));
    if (maxC <= 1e-8f)
    {
        return 0u;
    }
    int expShared = clamp(max(-16, int(floor(log2(maxC)))) + 16, 0, 31);
    float denom = exp2(float(expShared - 24));
    const int maxM = int(floor(maxC / denom + 0.5f));
    if (maxM >= 512)
    {
        denom *= 2.0f;
        expShared = min(expShared + 1, 31);
    }
    const uint r = min(uint(max(floor(safeC.r / denom + 0.5f), 0.0f)), 511u);
    const uint g = min(uint(max(floor(safeC.g / denom + 0.5f), 0.0f)), 511u);
    const uint b = min(uint(max(floor(safeC.b / denom + 0.5f), 0.0f)), 511u);
    return r | (g << 9u) | (b << 18u) | (uint(expShared) << 27u);
}

float3 restirGiUnpackRgb9e5(uint p)
{
    if (p == 0u)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const int expShared = int((p >> 27u) & 31u);
    const float scale = exp2(float(expShared - 24));
    const float3 m = float3(
        float(p & 511u),
        float((p >> 9u) & 511u),
        float((p >> 18u) & 511u));
    return m * scale;
}

uint restirGiPackDarkSteps8(float darkSteps)
{
    const float s = isfinite(darkSteps) ? clamp(darkSteps, -4.0f, 20.0f) : 0.0f;
    return min(uint(round((s + 4.0f) * 10.0f)), 240u);
}

float restirGiUnpackDarkSteps8(uint bits8)
{
    return clamp(float(min(bits8, 240u)) * 0.1f - 4.0f, -4.0f, 20.0f);
}

uint4 restirGiPackReservoir(RestirGiReservoir r)
{
    if (r.M == 0u)
    {
        return uint4(0u, 0u, 0u, 0u);
    }
    uint xWord = 0u;
    uint yWord = 0u;
    const uint nOct = restirGiPackOct16(r.hitN);
    if (r.kind == kRestirGiKindSky)
    {
        xWord = 0x80008000u;
        yWord = 0x8000u | (nOct << 16u);
    }
    else if (r.kind == kRestirGiKindFar)
    {
        const float safeT = isfinite(r.farHitT) ? clamp(r.farHitT, 0.01f, 256.0f) : 32.0f;
        xWord = (f32tof16(safeT) & 0xFFFFu) | 0x80010000u;
        yWord = 0x8001u | (nOct << 16u);
    }
    else
    {
        xWord = restirGiPackInt16(r.hitPosCamRel.x) | (restirGiPackInt16(r.hitPosCamRel.y) << 16u);
        yWord = restirGiPackInt16(r.hitPosCamRel.z) | (nOct << 16u);
    }
    const uint zWord = restirGiPackRgb9e5(r.radiance);
    const float safeW = (isfinite(r.W) && r.W > 0.0f) ? clamp(r.W, 0.0f, 65000.0f) : 0.0f;
    const uint wWord =
        (f32tof16(safeW) & 0xFFFFu) |
        ((min(r.M, 127u) & 0x7Fu) << 16u) |
        (r.freshThisFrame ? 0x00800000u : 0u) |
        (restirGiPackDarkSteps8(r.darkSteps) << 24u);
    return uint4(xWord, yWord, zWord, wWord);
}

RestirGiReservoir restirGiUnpackReservoir(uint4 p)
{
    RestirGiReservoir r;
    r.hitPosCamRel = float3(0.0f, 0.0f, 0.0f);
    r.hitN = float3(0.0f, 0.0f, 1.0f);
    r.radiance = float3(0.0f, 0.0f, 0.0f);
    r.W = 0.0f;
    r.M = (p.w >> 16u) & 0x7Fu;
    r.darkSteps = 0.0f;
    r.kind = kRestirGiKindLocal;
    r.farHitT = 0.0f;
    r.freshThisFrame = ((p.w & 0x00800000u) != 0u);
    if (r.M == 0u)
    {
        return r;
    }
    const uint zTag = p.y & 0xFFFFu;
    r.hitN = restirGiUnpackOct16(p.y >> 16u);
    if (zTag == 0x8000u)
    {
        r.kind = kRestirGiKindSky;
    }
    else if (zTag == 0x8001u)
    {
        r.kind = kRestirGiKindFar;
        r.farHitT = max(f16tof32(p.x & 0xFFFFu), 0.01f);
    }
    else
    {
        r.kind = kRestirGiKindLocal;
        r.hitPosCamRel = float3(
            restirGiUnpackInt16(p.x & 0xFFFFu),
            restirGiUnpackInt16(p.x >> 16u),
            restirGiUnpackInt16(zTag));
    }
    r.radiance = restirGiUnpackRgb9e5(p.z);
    const float wRaw = f16tof32(p.w & 0xFFFFu);
    r.W = (isfinite(wRaw) && wRaw > 0.0f) ? wRaw : 0.0f;
    r.darkSteps = restirGiUnpackDarkSteps8(p.w >> 24u);
    return r;
}

// Shared Ray Reconstruction bypass room-light lift used by both 1-spp diffuse bounce and ReSTIR GI.
float4 dxrApplyRrBypassRoomLight(float4 diffGiOut, float3 hitWorldPos, float3 worldN, float3 primaryAlbedo)
{
    if (diffGiOut.a <= 0.0f)
    {
        return diffGiOut;
    }
    const float4 smoothLight = dxrAirLightOn(hitWorldPos, worldN, worldN);
    if (uDxrHitLight.z > 0.0f && smoothLight.a > 0.0f)
    {
        SamplerState sRoomClamp = SamplerDescriptorHeap[min(uSrvHeapFrameBase >> 15u, 2u) * 16u + 8u];
        const float3 ambient = dxrRasterAmbient(worldN, sRoomClamp);
        const float3 raised = firedodoRoomLight(smoothLight.rgb, ambient, smoothLight.a, uDxrHitLight.z,
            firedodoRoomLightCounted(dot(ambient, float3(0.2126f, 0.7152f, 0.0722f)), uDxrHitLight.w));
        const float3 gain = min(raised / max(smoothLight.rgb, 1e-6f), 16.0f);
        diffGiOut.rgb = diffGiOut.rgb * gain + primaryAlbedo * (raised - smoothLight.rgb * gain);
    }
    diffGiOut.a = firedodoAlphaOfDarkSteps(0.0f);
    return diffGiOut;
}
)") + std::string(R"(
// Shared deterministic sun shadow RayQuery helper (called by both CSDxrSunShadowOnlyMain
// during the pre-lit pass and CSDxrBindlessTraceMain when no pretraced shadow is bound).
void dxrTraceSunShadowRay(
    float3 hitWorldPos,
    float3 worldN,
    float viewDist,
    float ndotv,
    bool hasPrimaryAlbedoGBuf,
    uint pFlags8,
    uint maxShadowReflSteps,
    out float shadowVis,
    out float shadowHitT,
    out bool shadowHitRigged)
{
    float3 sunDir = uDxrSunDirAndMaxDist.xyz;
    const float sunLenSq = dot(sunDir, sunDir);
    sunDir = (sunLenSq > 1e-8f) ? (sunDir * rsqrt(sunLenSq)) : float3(0.0f, 0.0f, 1.0f);
    const float maxShadowDist = (uDxrSunDirAndMaxDist.w > 0.1f) ? uDxrSunDirAndMaxDist.w : 256.0f;

    shadowVis = 1.0f;
    shadowHitT = 0.0f;
    shadowHitRigged = false;

    const float nDotL = dot(worldN, sunDir);
    if (nDotL <= 0.0f)
    {
        shadowVis = 0.0f;
        return;
    }

    const bool sunSurfRigged = hasPrimaryAlbedoGBuf && ((pFlags8 & 5u) == 5u);
    const bool sunSurfRiggedCutout = hasPrimaryAlbedoGBuf && ((pFlags8 & 13u) == 13u);
    const bool sharpBodySunShadow = dxrSkinSharpShadowFloorActive() && sunSurfRigged && !sunSurfRiggedCutout;
    // R108 + Small-object contact shadows: static world geometry uses a tight distance-adaptive
    // origin bias (~6mm + 4mm TMin) so small props/clutter/cups cast grounded sun shadows without
    // detachment, while curved rigged avatar meshes keep terminator-safe grazing bias.
    const float grazingSun = 1.0f - saturate(nDotL);
    const float staticSunNormBias = clamp((0.0012f + 0.0022f * (1.0f - ndotv)) * min(viewDist, 32.0f), 0.006f, 0.028f);
    const float riggedSunNormBias = clamp(
        (0.0020f + 0.0035f * (1.0f - ndotv)) * min(viewDist, 24.0f),
        sunSurfRiggedCutout ? 0.012f : (sharpBodySunShadow ? 0.0018f : 0.009f),
        0.032f);
    const float shNormBias = sunSurfRigged
        ? (riggedSunNormBias * (1.0f + (sunSurfRiggedCutout ? 1.10f : (sharpBodySunShadow ? 0.65f : 0.75f)) * grazingSun * grazingSun))
        : (staticSunNormBias * (1.0f + 0.60f * grazingSun * grazingSun));
    const float3 shadowOrigin = hitWorldPos +
        worldN * shNormBias +
        sunDir * ((sunSurfRigged ? (sunSurfRiggedCutout ? 0.012f : (sharpBodySunShadow ? 0.0015f : 0.007f)) : 0.004f) * grazingSun);
    // Keep sun shadow rays deterministic along sunDir so 1-spp Owen-Sobol cone jitter does not strobe
    // dense alpha-cutout foliage (e.g. cherry blossom canopies). Soft contact-hardening penumbra is
    // already applied deterministically in CSScreenSpaceSunShadowMaskMain via blockerHitT.
    const float3 shadowRayDir = sunDir;
    RayDesc shadowRay;
    shadowRay.Origin = shadowOrigin;
    shadowRay.Direction = shadowRayDir;
    shadowRay.TMin = sunSurfRigged ? (sunSurfRiggedCutout ? 0.010f : (sharpBodySunShadow ? 0.0015f : 0.006f)) : 0.004f;
    shadowRay.TMax = maxShadowDist;

    float shadowTrans = 1.0f;
    float minAlphaHitT = 1e9f;
    // On rigged surfaces, force non-opaque candidate evaluation so DXR 1.2 hardware OMM OPAQUE
    // microtriangles and FORCE_OPAQUE curved hair caps cannot bypass hairSelfFade (1..4.5 cm)
    // or DOM hair transmittance; static/opaque non-rigged blockers still commit in 1 step with 0 fetches.
    const uint sunShadowRayFlags = sunSurfRigged ? RAY_FLAG_FORCE_NON_OPAQUE : RAY_FLAG_NONE;
    FIREDODO_RAYQUERY rqShadow;
    rqShadow.TraceRayInline(
        gSceneTlas,
        sunShadowRayFlags,
        0x02u,
        shadowRay);

    uint shadowSteps = 0u;
    uint emptyAlphaSkips = 0u;
    const uint shadowMaxSteps = max(maxShadowReflSteps, 96u);
    while (rqShadow.Proceed() && shadowSteps < shadowMaxSteps)
    {
        if (rqShadow.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE)
        {
            const float rawCandT = rqShadow.CandidateTriangleRayT();
            const float candT = max(rawCandT, 0.25f);
            const uint candInstId = rqShadow.CandidateInstanceID();
            const bool candIsRiggedHair = (candInstId < uInstanceCount) && (gInstanceMeta[candInstId].vbArenaKind == 2u);
            const bool candIsOpaqueInst = (candInstId < uInstanceCount) &&
                ((gInstanceMeta[candInstId].materialFlags & (16u | 16384u | 65536u | 524288u | 16777216u)) == 0u) &&
                (gInstanceMeta[candInstId].uvScaleAndCutoff.z <= 0.0f);
            const bool candIsOpaqueRigged = candIsRiggedHair && candIsOpaqueInst;
            const bool candIsSolidAvatarBody = candIsRiggedHair &&
                ((gInstanceMeta[candInstId].materialFlags & 0x80000000u) != 0u);
            const bool candUseSharpBodyShadow = dxrSkinSharpShadowFloorActive() && candIsSolidAvatarBody;
            // Suppress razor-sharp 1-texel self-shadow acne and curved BLAS terminator triangles
            // when stacked hair cards cast onto the same head/scalp within 1..4.5 cm; solid BoM/opaque
            // avatar heads, noses, limbs, and clothing use a tight 1.2..3.2 mm self-fade and real blocker
            // distance so nose/eyelid/lip shadows stay grounded without Peter-Panning onto the philtrum.
            const float hairSelfFade = (sunSurfRigged && candIsRiggedHair)
                ? (candUseSharpBodyShadow
                    ? smoothstep(0.0012f, 0.0032f, rawCandT)
                    : smoothstep(0.010f, 0.045f, rawCandT))
                : 1.0f;
            // Fast zero-fetch opaque blocker commit: static opaque walls/roofs (and solid rigged
            // limbs past their self-fade zone) commit immediately without VB/IB/texture reads.
            if (candIsOpaqueInst && (!candIsRiggedHair || hairSelfFade >= 0.999f))
            {
                shadowTrans = 0.0f;
                rqShadow.CommitNonOpaqueTriangleHit();
                rqShadow.Abort();
                break;
            }
            if (hairSelfFade <= 1e-3f && emptyAlphaSkips < 160u)
            {
                ++emptyAlphaSkips;
                continue;
            }
            // Wildfire R159c: Keep DXR alpha-cutout shadow transmittance strictly commutative
            // (order-independent across arbitrary hardware BVH visit order) by computing shMipLod
            // solely from each candidate's own candT and giving overlapping foliage generous budgets.
            const float shMipLodBase = clamp(log2(max(candT * 0.14f, 1.0f)), 0.25f, 1.25f);
            const float shMipLod = (sunSurfRigged && candIsRiggedHair && !candUseSharpBodyShadow)
                ? max(shMipLodBase, 2.75f)
                : shMipLodBase;
            const float cov = evaluateDxrCandidateAlphaCoverage(
                candInstId,
                rqShadow.CandidatePrimitiveIndex(),
                rqShadow.CandidateTriangleBarycentrics(),
                shMipLod);
            if (cov <= 0.01f && emptyAlphaSkips < 160u)
            {
                ++emptyAlphaSkips;
                continue;
            }
            ++shadowSteps;
            if (cov > 0.15f && hairSelfFade > 0.15f)
            {
                const float hitRecT = candUseSharpBodyShadow ? max(rawCandT, 0.015f) : candT;
                if (hitRecT < minAlphaHitT)
                {
                    minAlphaHitT = hitRecT;
                    shadowHitRigged = candIsRiggedHair;
                }
            }
            // Phase 4C: Deep-Opacity-Map-style multi-layer hair transmittance — outer wisps filter
            // sunlight smoothly (~26% per layer) before dense overlapping cores reach full shadow.
            // Solid opaque/BoM rigged heads, noses, limbs, and clothing commit full solid shadows.
            const bool candIsHairDom = candIsRiggedHair && !candIsOpaqueRigged && (dxrHairAnisoStrength() > 1e-3f);
            const bool candEffHairDom = candIsHairDom && !candUseSharpBodyShadow;
            const bool candSolidCommitEligible = candIsOpaqueRigged || candUseSharpBodyShadow;
            if (cov >= 0.98f && !candEffHairDom && (!(sunSurfRigged && candIsRiggedHair) || (candSolidCommitEligible && hairSelfFade >= 0.999f)))
            {
                shadowTrans = 0.0f;
                rqShadow.CommitNonOpaqueTriangleHit();
                rqShadow.Abort();
                break;
            }
            const float effCov = candIsHairDom ? (cov * 0.74f) : cov;
            const float bodyEffCov = candUseSharpBodyShadow ? cov : effCov;
            const float selfEffCov = ((sunSurfRiggedCutout && candEffHairDom) ? (bodyEffCov * 0.55f) : bodyEffCov) * hairSelfFade;
            shadowTrans *= (1.0f - selfEffCov);
            if (shadowTrans <= 0.02f)
            {
                shadowTrans = 0.0f;
                rqShadow.CommitNonOpaqueTriangleHit();
                rqShadow.Abort();
                break;
            }
        }
        else
        {
            ++shadowSteps;
        }
    }
    if (rqShadow.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
    {
        shadowVis = 0.0f;
        shadowHitT = max(rqShadow.CommittedRayT(), 0.015f);
        const uint hitInstId = rqShadow.CommittedInstanceID();
        shadowHitRigged = (hitInstId < uInstanceCount) && (gInstanceMeta[hitInstId].vbArenaKind == 2u);
    }
    else
    {
        shadowVis = saturate(shadowTrans);
        if (shadowVis < 0.98f && minAlphaHitT < 1e8f)
        {
            shadowHitT = minAlphaHitT;
        }
        else
        {
            shadowHitRigged = false;
        }
    }
}
)") + std::string(R"(
void dxrTracePixelBody(uint2 dtid)
{
    const uint reflSlot   = (uReflUavSlot != 0u)   ? min(uReflUavSlot, 32767u)   : 8206u;
    const uint shadowSlot = (uShadowUavSlot != 0u) ? min(uShadowUavSlot, 32767u) : 8207u;
    const uint depthSlot  = (uDepthSrvSlot != 0u)  ? min(uDepthSrvSlot, 32767u)  : 8201u;
    const uint thinSlot   = (uThinGBufSrvSlot != 0u) ? min(uThinGBufSrvSlot, 32767u) : 8202u;

    RWTexture2D<float4> uReflOut   = ResourceDescriptorHeap[uSrvHeapFrameBase + reflSlot];
    RWTexture2D<float4> uShadowOut = ResourceDescriptorHeap[uSrvHeapFrameBase + shadowSlot];

    uint vpW = uViewportWidth;
    uint vpH = uViewportHeight;
    if (vpW == 0u || vpH == 0u)
    {
        uReflOut.GetDimensions(vpW, vpH);
    }
    if (dtid.x >= vpW || dtid.y >= vpH || vpW == 0u || vpH == 0u)
    {
        return;
    }

    Texture2D<float>  tDepth    = ResourceDescriptorHeap[uSrvHeapFrameBase + depthSlot];
    Texture2D<float4> tThinGBuf = ResourceDescriptorHeap[uSrvHeapFrameBase + thinSlot];

    const float rawDepth = tDepth.Load(int3(dtid.xy, 0));
    const bool reverseZ = ((uDxrFlags.x & 1u) != 0u);
    const bool dlssRrActive = ((uDxrFlags.x & 4u) != 0u);
    const bool writeRrGuides = ((uDxrFlags.x & 16u) != 0u);
    const bool traceSunShadows = ((uDxrFlags.x & 32u) != 0u);
    const bool traceReflections = ((uDxrFlags.x & 64u) != 0u);
    const bool usePretracedSunShadow = ((uDxrFlags.x & 128u) != 0u);
    const bool writeRrHitDist = writeRrGuides && ((uDxrRadCacheParams.z & 1u) != 0u);
    const bool nrcActive = ((uDxrRadCacheParams.z & 128u) != 0u) && (uDxrRadCacheParams.x > 0u);
    const bool nrcWarmup = nrcActive && ((uDxrRadCacheParams.z & 256u) != 0u);
    const bool radCacheActive = !nrcActive && ((uDxrRadCacheParams.z & 2u) != 0u) && (uDxrRadCacheParams.x > 0u);
    const bool multiBounceActive = (uDxrMultiBounceParams.x > 0.5f) && ((uDxrRadCacheParams.z & 4u) != 0u);
    const bool splitDiffGiActive = ((uDxrRadCacheParams.z & 8u) != 0u);
    const bool rrBypassDiffModulate = splitDiffGiActive && ((uDxrRadCacheParams.z & 16u) != 0u);
    const bool ptReplaceIndirect = ((uDxrRadCacheParams.z & 32u) != 0u);
    const bool replaceSpecIndirect = ptReplaceIndirect || ((uDxrRadCacheParams.z & 64u) != 0u);
    const uint restirGiSlotBase = uint(max(uDxrAirLight.w, 0.0f) + 0.5f);
    const bool restirGiActive = splitDiffGiActive && ((uDxrRadCacheParams.z & 512u) != 0u) && (restirGiSlotBase > 0u);
    // Round 56 (ARCH C12): unpack configurable alpha-candidate step caps from uDxrFlags.x[8..31].
    // Zero bits preserve legacy caps (12/8/6).
    const uint dxrAlphaCapPrimaryRaw   = (uDxrFlags.x >> 8u)  & 0xFFu;
    const uint dxrAlphaCapSecondaryRaw = (uDxrFlags.x >> 16u) & 0xFFu;
    const uint dxrAlphaCapBounceRaw    = (uDxrFlags.x >> 24u) & 0xFFu;
    const uint maxShadowReflSteps = (dxrAlphaCapPrimaryRaw   >= 6u) ? min(dxrAlphaCapPrimaryRaw,   64u) : 12u;
    const uint maxSecondarySteps  = (dxrAlphaCapSecondaryRaw >= 4u) ? min(dxrAlphaCapSecondaryRaw, 32u) : 8u;
    const uint maxPrimLookupSteps = min(maxSecondarySteps, 12u);
    const uint maxBounceSteps     = (dxrAlphaCapBounceRaw    >= 4u) ? min(dxrAlphaCapBounceRaw,    24u) : 6u;
    const bool isSky = reverseZ ? (rawDepth <= 1e-6f) : (rawDepth >= 0.999999f);
    if (isSky)
    {
        uShadowOut[dtid.xy] = float4(1.0f, 0.0f, 0.0f, 0.0f);
        uReflOut[dtid.xy]   = float4(0.0f, 0.0f, 0.0f, 0.0f);
        if (restirGiActive)
        {
            RWTexture2D<uint4> uRestirGiTemp = ResourceDescriptorHeap[uSrvHeapFrameBase + restirGiSlotBase + 3u];
            uRestirGiTemp[dtid.xy] = uint4(0u, 0u, 0u, 0u);
        }
        else if (splitDiffGiActive)
        {
            RWTexture2D<float4> uDiffGiOut = ResourceDescriptorHeap[uSrvHeapFrameBase + 8221u];
            uDiffGiOut[dtid.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        }
        if (writeRrGuides)
        {
            RWTexture2D<float4> uRrDiff = ResourceDescriptorHeap[uSrvHeapFrameBase + 8235u];
            RWTexture2D<float4> uRrSpec = ResourceDescriptorHeap[uSrvHeapFrameBase + 8236u];
            RWTexture2D<float4> uRrNorm = ResourceDescriptorHeap[uSrvHeapFrameBase + 8237u];
            uRrDiff[dtid.xy] = float4(0.5f, 0.5f, 0.5f, 1.0f);
            uRrSpec[dtid.xy] = float4(0.0f, 0.0f, 0.0f, 1.0f);
            uRrNorm[dtid.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
            if (writeRrHitDist)
            {
                RWTexture2D<float> uRrHitDist = ResourceDescriptorHeap[uSrvHeapFrameBase + 8247u];
                uRrHitDist[dtid.xy] = 65504.0f;
            }
        }
        return;
    }

    const float4 thin = tThinGBuf.Load(int3(dtid.xy, 0));
    float3 worldN = decodeOctahedralNormal(thin.rg);
    const float roughness = saturate(thin.b);

    const float2 uv = (float2(dtid.xy) + 0.5f) / float2(vpW, vpH);
    const float2 ndcXy = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    const float3 nearWorldPos = unprojectDxrPoint(ndcXy, reverseZ ? 1.0f : 0.0f);
    const float3 hitWorldPos  = unprojectDxrPoint(ndcXy, rawDepth);

    const float3 viewRayVec = hitWorldPos - nearWorldPos;
    const float viewDist = sqrt(max(dot(viewRayVec, viewRayVec), 1e-8f));
    const float3 incidentDir = viewRayVec / viewDist;
    // R79b + Wildfire R158: Only negate genuinely back-facing thin-GBuffer normals (dot < -0.50);
    // grazing normals quantized slightly below 0 by 10-bit octahedral encoding project forward instead
    // of flipping 180 deg into solid curved PBR meshes.
    {
        const float3 dxrViewDir = -incidentDir;
        float dxrNv = dot(worldN, dxrViewDir);
        if (dxrNv < -0.50f)
        {
            worldN = -worldN;
            dxrNv = -dxrNv;
        }
        if (dxrNv < 0.03f)
        {
            const float3 projN = worldN - dxrViewDir * (dxrNv - 0.03f);
            const float projLenSq = dot(projN, projN);
            worldN = (projLenSq > 1e-8f && isfinite(projLenSq)) ? (projN * rsqrt(projLenSq)) : dxrViewDir;
        }
    }
    const float ndotv = saturate(dot(worldN, -incidentDir));
    const float normalBias = clamp((0.0025f + 0.0045f * (1.0f - ndotv)) * min(viewDist, 48.0f), 0.018f, 0.12f);
    const float3 rayOrigin = hitWorldPos + worldN * normalBias;

    // Read rasterized Primary Albedo + Material Flags G-buffer (SRV 8238u) ONCE up front
    // so both sun shadow bias/DOM rules and primary material lookup share the single Load.
    const bool hasPrimaryAlbedoGBuf = ((uDxrFlags.z & 2u) != 0u);
    float4 primGbuf = float4(0.0f, 0.0f, 0.0f, 0.0f);
    uint pFlags8 = 0u;
    if (hasPrimaryAlbedoGBuf)
    {
        Texture2D<float4> tPrimaryAlbedo = ResourceDescriptorHeap[uSrvHeapFrameBase + 8238u];
        primGbuf = tPrimaryAlbedo.Load(int3(dtid.xy, 0));
        pFlags8 = uint(primGbuf.a * 255.0f + 0.5f);
    }
)") + std::string(R"(
    // 1. Sun Shadow Ray (DXR 1.1 Inline RayQuery, or reuse pre-lit current-frame R16G16_FLOAT slot 25340u)
    float3 sunDir = uDxrSunDirAndMaxDist.xyz;
    const float sunLenSq = dot(sunDir, sunDir);
    sunDir = (sunLenSq > 1e-8f) ? (sunDir * rsqrt(sunLenSq)) : float3(0.0f, 0.0f, 1.0f);
    const float maxShadowDist = (uDxrSunDirAndMaxDist.w > 0.1f) ? uDxrSunDirAndMaxDist.w : 256.0f;

    float shadowVis = 1.0f;
    float shadowHitT = 0.0f;
    bool shadowHitRigged = false;
    if (traceSunShadows)
    {
        if (usePretracedSunShadow)
        {
            Texture2D<float2> tPretracedSunShadow = ResourceDescriptorHeap[uSrvHeapFrameBase + 25340u];
            const float2 preSh = tPretracedSunShadow.Load(int3(dtid.xy, 0));
            shadowVis = saturate(preSh.x);
            shadowHitT = abs(preSh.y);
            shadowHitRigged = (preSh.y < 0.0f);
        }
        else
        {
            dxrTraceSunShadowRay(
                hitWorldPos, worldN, viewDist, ndotv,
                hasPrimaryAlbedoGBuf, pFlags8, maxShadowReflSteps,
                shadowVis, shadowHitT, shadowHitRigged);
        }
    }
    float reflHitDist = 0.0f;
    bool reflHitDistValid = false;
    bool tracedReflRay = false;
)") + std::string(R"(
    // 2. Primary Surface Material Lookup + Glossy Reflection Ray
    const float roughCut = (uDxrCameraOriginAndRoughCut.w > 0.01f) ? uDxrCameraOriginAndRoughCut.w : 0.35f;
    const float mirrorMetallic = saturate(thin.a);
    const bool isMirrorHintPx = (roughness <= 0.18f && mirrorMetallic >= 0.50f && mirrorMetallic < 0.90f);
    const float effMirrorMetallic = isMirrorHintPx ? max(mirrorMetallic, 0.85f) : mirrorMetallic;
    const float effRoughCut = lerp(min(roughCut, 0.18f), roughCut, effMirrorMetallic);

    float sharedPrimMetallic = isMirrorHintPx ? effMirrorMetallic : 0.0f;
    float gbufAuthoredMetal = 0.0f;
    float3 sharedPrimRawAlbedo = float3(0.18f, 0.18f, 0.18f);
    float3 sharedPrimEmissive = float3(0.0f, 0.0f, 0.0f);
    bool sharedPrimHit = false;
    bool primIsPbr = false;
    bool primIsExplicitMirror = false;
    bool primIsRiggedCutout = false;
    bool primIsRiggedSurface = false;
    bool primHasEmissiveGbuf = false;

    // Wildfire R153 (PT Steg 1A): Reuse rasterized Primary Albedo + Material Flags G-buffer (SRV 8238u)
    // loaded above to skip the wasted primary TLAS lookup ray (rqPrimShared) on ~98-99% of pixels and
    // eliminate the 0.18 grey fallback on surfaces omitted from TLAS (terrain, impostors, >4096 static parts).
    if (hasPrimaryAlbedoGBuf && (pFlags8 & 1u) != 0u)
    {
        sharedPrimHit = true;
        sharedPrimRawAlbedo = dxrSrgbToLinearRgb(primGbuf.rgb);
        primIsPbr = (pFlags8 & 2u) != 0u;
        primIsRiggedSurface = (pFlags8 & 4u) != 0u;
        primIsRiggedCutout = (pFlags8 & 12u) == 12u;
        const bool primIsPbrSkin = ((pFlags8 & 30u) == 22u) && (((pFlags8 >> 6u) & 3u) == 0u) && (roughness > 0.18f);
        primIsExplicitMirror = ((pFlags8 & 16u) != 0u) && !primIsPbrSkin;
        primHasEmissiveGbuf = (pFlags8 & 32u) != 0u;
        const float gbufMetal = float((pFlags8 >> 6u) & 3u) * (1.0f / 3.0f);
        gbufAuthoredMetal = primIsPbr ? gbufMetal : 0.0f;
        sharedPrimMetallic = isMirrorHintPx ? effMirrorMetallic : (primIsPbr ? gbufMetal : 0.0f);
    }

    // Metal has no light of its own, only what it reflects. When the traced light takes the place of the raster
    // reflections, rough metal needs its ray as well. With a limit in between, the grains of a roughness map that
    // lies around it jump between the dark room and the bright probe.
    const bool tracesRoughMetal = replaceSpecIndirect && primIsPbr && gbufAuthoredMetal >= 0.30f;

    const bool needPrimLookupRay =
        !isMirrorHintPx &&
        ((!sharedPrimHit && (writeRrGuides || uDxrIndirectParams.x > 0.0f || (traceReflections && mirrorMetallic >= 0.20f && roughness < effRoughCut))) ||
         (sharedPrimHit && writeRrGuides && dlssRrActive && primHasEmissiveGbuf));
    if (needPrimLookupRay)
    {
        // R108: Tighten primary guide ray back-off (1.5cm vs 8cm) and verify hit depth matches the
        // rasterized surface so foreground hair/avatar silhouettes never contaminate background uRrDiff.
        const float primBackOff = max(0.015f, 0.003f * min(viewDist, 128.0f));
        const float primMaxDrift = max(0.045f, 0.014f * min(viewDist, 128.0f));
        RayDesc primRay;
        primRay.Origin = hitWorldPos - incidentDir * primBackOff;
        primRay.Direction = incidentDir;
        primRay.TMin = 0.001f;
        primRay.TMax = primBackOff * 3.0f;

        FIREDODO_RAYQUERY rqPrimShared;
        rqPrimShared.TraceRayInline(gSceneTlas, RAY_FLAG_NONE, 0x01u, primRay);
        uint primStepsS = 0u;
        while (rqPrimShared.Proceed() && primStepsS < maxPrimLookupSteps)
        {
            ++primStepsS;
            if (rqPrimShared.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE)
            {
                if (evaluateDxrCandidateAlphaPassed(
                        rqPrimShared.CandidateInstanceID(),
                        rqPrimShared.CandidatePrimitiveIndex(),
                        rqPrimShared.CandidateTriangleBarycentrics(),
                        rqPrimShared.CandidateObjectToWorld3x4()))
                {
                    rqPrimShared.CommitNonOpaqueTriangleHit();
                }
            }
        }
        if (rqPrimShared.CommittedStatus() == COMMITTED_TRIANGLE_HIT &&
            abs(rqPrimShared.CommittedRayT() - primBackOff) <= primMaxDrift)
        {
            const uint primInstId = rqPrimShared.CommittedInstanceID();
            float3 primN = float3(0.0f, 0.0f, 1.0f);
            float primRough = 0.5f;
            float primOrmMetalScale = 1.0f;
            float3 primEmTexRgb = float3(1.0f, 1.0f, 1.0f);
            const float4 primSample = sampleDxrHitAlbedoAndNormal(
                primInstId,
                rqPrimShared.CommittedPrimitiveIndex(),
                rqPrimShared.CommittedTriangleBarycentrics(),
                rqPrimShared.CommittedObjectToWorld3x4(),
                0.0f,
                primN,
                primRough,
                primOrmMetalScale,
                primEmTexRgb);
            if ((uDxrFlags.z & 1u) != 0u && primInstId < uInstanceCount)
            {
                const uint primMetaIdx = resolveDxrHitMetaIndex(primInstId, rqPrimShared.CommittedPrimitiveIndex());
                StructuredBuffer<float4> gInstanceHdrExtras = ResourceDescriptorHeap[uSrvHeapFrameBase + 8231u];
                const float4 primExtras = gInstanceHdrExtras[primMetaIdx];
                sharedPrimEmissive = max(primExtras.xyz, float3(0.0f, 0.0f, 0.0f)) * primEmTexRgb;
                if (!sharedPrimHit)
                {
                    uint primFlags = gInstanceMeta[primMetaIdx].materialFlags;
                    primIsPbr = (primFlags & 32u) != 0u;
                    const bool primAlphaGlass = (gInstanceMeta[primMetaIdx].baseColor.a < 0.98f) && ((primFlags & 2u) != 0u);
                    const bool primHasOrm = gInstanceMeta[primMetaIdx].ormHeapIdx != 0u;
                    primIsRiggedSurface = (gInstanceMeta[primInstId].vbArenaKind == 2u) || ((primFlags & 128u) != 0u);
                    primIsRiggedCutout = (gInstanceMeta[primInstId].vbArenaKind == 2u) &&
                        ((gInstanceMeta[primMetaIdx].uvScaleAndCutoff.z > 0.0f) || ((primFlags & (16u | 16384u)) != 0u));
                    const float primScalarMetal = saturate(primExtras.w);
                    const bool primExplicitRecv = ((primFlags & 0x00400000u) != 0u) && ((primFlags & 128u) == 0u);
                    sharedPrimMetallic = primIsPbr
                        ? ((primExplicitRecv && primHasOrm && primOrmMetalScale >= 0.50f)
                            ? max(saturate(primScalarMetal * primOrmMetalScale), primOrmMetalScale)
                            : saturate(primScalarMetal * primOrmMetalScale))
                        : 0.0f;
                    sharedPrimRawAlbedo = clamp(primSample.rgb, 0.0f, 1.0f);
                    if (primExplicitRecv && (roughness <= 0.18f))
                    {
                        const float primMaxAlb = max(sharedPrimRawAlbedo.r, max(sharedPrimRawAlbedo.g, sharedPrimRawAlbedo.b));
                        primIsExplicitMirror = !primIsPbr || (sharedPrimMetallic >= 0.50f) || (!primAlphaGlass && primMaxAlb <= 0.05f && roughness <= 0.12f);
                    }
                    sharedPrimHit = true;
                }
            }
            else if (!sharedPrimHit)
            {
                sharedPrimHit = true;
                uint primFlags = 0u;
                bool primAlphaGlass = false;
                bool primHasOrm = false;
                if (primInstId < uInstanceCount)
                {
                    const uint primMetaIdx = resolveDxrHitMetaIndex(primInstId, rqPrimShared.CommittedPrimitiveIndex());
                    primFlags = gInstanceMeta[primMetaIdx].materialFlags;
                    primIsPbr = (primFlags & 32u) != 0u;
                    primAlphaGlass = (gInstanceMeta[primMetaIdx].baseColor.a < 0.98f) && ((primFlags & 2u) != 0u);
                    primHasOrm = gInstanceMeta[primMetaIdx].ormHeapIdx != 0u;
                    primIsRiggedSurface = (gInstanceMeta[primInstId].vbArenaKind == 2u) || ((primFlags & 128u) != 0u);
                    primIsRiggedCutout = (gInstanceMeta[primInstId].vbArenaKind == 2u) &&
                        ((gInstanceMeta[primMetaIdx].uvScaleAndCutoff.z > 0.0f) || ((primFlags & (16u | 16384u)) != 0u));
                }
                const bool primExplicitRecv = ((primFlags & 0x00400000u) != 0u) && ((primFlags & 128u) == 0u);
                sharedPrimMetallic = primIsPbr
                    ? ((primExplicitRecv && primHasOrm && primOrmMetalScale >= 0.50f)
                        ? max(saturate(mirrorMetallic * primOrmMetalScale), primOrmMetalScale)
                        : saturate(mirrorMetallic * primOrmMetalScale))
                    : 0.0f;
                sharedPrimRawAlbedo = clamp(primSample.rgb, 0.0f, 1.0f);
                if (primExplicitRecv && (roughness <= 0.18f))
                {
                    const float primMaxAlb = max(sharedPrimRawAlbedo.r, max(sharedPrimRawAlbedo.g, sharedPrimRawAlbedo.b));
                    primIsExplicitMirror = !primIsPbr || (sharedPrimMetallic >= 0.50f) || (!primAlphaGlass && primMaxAlb <= 0.05f && roughness <= 0.12f);
                }
            }
        }
    }

)") + std::string(R"(
    const bool actAsPlanarMirrorPx = isMirrorHintPx || primIsExplicitMirror;
    const bool isMetallicTexturedMirrorPx = actAsPlanarMirrorPx && primIsPbr && sharedPrimHit && (gbufAuthoredMetal >= 0.50f);
    const float3 mirTexturedTintRgb = lerp(float3(0.04f, 0.04f, 0.04f), sharedPrimRawAlbedo, gbufAuthoredMetal);
    const float mirTexturedTintPeak = saturate(max(mirTexturedTintRgb.r, max(mirTexturedTintRgb.g, mirTexturedTintRgb.b)));
    const float nonMirrorMetal = sharedPrimHit
        ? (primIsPbr ? sharedPrimMetallic : (mirrorMetallic * 0.35f))
        : (mirrorMetallic * 0.35f);
    const float3 nonMirrorBaseAlb = sharedPrimHit ? sharedPrimRawAlbedo : float3(0.18f, 0.18f, 0.18f);
    const float3 nonMirrorF0Rgb = lerp(float3(0.04f, 0.04f, 0.04f), nonMirrorBaseAlb, nonMirrorMetal);
    const float fresnelPow5 = pow(1.0f - ndotv, 5.0f);
    const float3 nonMirrorGrazingLimit = lerp(
        float3(0.55f, 0.55f, 0.55f) * saturate(1.0f - roughness),
        float3(1.0f, 1.0f, 1.0f),
        nonMirrorMetal);
    const float3 nonMirrorFresnelRgb = nonMirrorF0Rgb + max(nonMirrorGrazingLimit - nonMirrorF0Rgb, 0.0f) * fresnelPow5;

    // Rigged dielectric surfaces (e.g. glossy normal-mapped hair, latex, or fabric) are never planar mirrors:
    // keep them on GGX lobe sampling & positive alpha so ReBLUR denoises them cleanly. Smooth synthetic
    // cornea eyeballs (both legacy and PBR, explicitly tagged !effPbrFlag && !hasEmissive && metal2Bit == 3u)
    // trace a clean deterministic mirror ray so reflected windows/sky/lights stay glassy-sharp.
    const bool primIsEyeCornea = hasPrimaryAlbedoGBuf && !actAsPlanarMirrorPx &&
        (((pFlags8 & 59u) == 1u) && (((pFlags8 >> 6u) & 3u) == 3u) && (mirrorMetallic < 0.25f));
    const bool isRiggedDielectricPx = primIsRiggedSurface && !actAsPlanarMirrorPx && (gbufAuthoredMetal < 0.30f);
    const bool isSmoothMirrorPx = (roughness <= 0.08f) && !isRiggedDielectricPx;
    const bool isEyeSharpReflPx = isSmoothMirrorPx || primIsEyeCornea;

    float4 reflColor = (traceReflections && isEyeSharpReflPx)
        ? float4(0.0f, 0.0f, 0.0f, -1e-4f)
        : float4(0.0f, 0.0f, 0.0f, 0.0f);
    if (traceReflections && (!primIsRiggedCutout && (tracesRoughMetal || (roughness < effRoughCut && !(primIsRiggedCutout && roughness > 0.12f)))))
    {
        tracedReflRay = true;
        // R82 (DXR 6.4): Keep smooth/explicit mirrors razor sharp; importance-sample GGX lobe on glossy rough surfaces.
        const float3 reflDir = (isEyeSharpReflPx || actAsPlanarMirrorPx)
            ? normalize(reflect(incidentDir, worldN))
            : sampleDxrGgxReflectionDir(worldN, incidentDir, roughness, dtid.xy, uDxrFlags.w);
        // Eyeballs sit recessed behind eyelids, lashes, and brow (~4-15 mm away); use a tight ~3.8 mm
        // origin + TMin on synthetic corneas so the socket occludes bright open sky instead of skipping past it.
        const float3 eyeReflOrigin = hitWorldPos + worldN * clamp(viewDist * 0.0015f, 0.0018f, 0.008f);
        RayDesc reflRay;
        reflRay.Origin = primIsEyeCornea ? eyeReflOrigin : rayOrigin;
        reflRay.Direction = reflDir;
        reflRay.TMin = primIsEyeCornea ? 0.002f : 0.015f;
        reflRay.TMax = maxShadowDist;

        uint reflHitInstId = 0u;
        uint reflHitPrimIdx = 0u;
        float reflHitRayT = maxShadowDist;
        float2 reflHitBary = float2(0.0f, 0.0f);
        float3x4 reflHitO2W = (float3x4)0;
        // Use deterministic mirror opaque+overlay compositing for explicit mirrors, smooth chrome
        // (roughness <= 0.08), AND glossy shiny PBR floors (roughness <= 0.15) so alpha-blend trees,
        // foliage, and sheer curtains stay 100% noise-free in shiny reflections instead of boiling at 1 spp.
        const bool detMirrorReflAlpha = actAsPlanarMirrorPx || isSmoothMirrorPx || (roughness <= 0.15f);
        const uint detMirrorMaxOverlays = (actAsPlanarMirrorPx || isSmoothMirrorPx) ? 4u : 2u;
        const float reflStochU = detMirrorReflAlpha ? -1.0f : dxrSampleOwenSobol2D(dtid.xy, uDxrFlags.w, 6u).x;
        float reflMinOverlayT = 1e30f;
        const bool reflGeomHit = detMirrorReflAlpha
            ? dxrTraceMirrorOpaqueHit(
                reflRay,
                0x01u,
                maxShadowReflSteps,
                reflHitInstId,
                reflHitPrimIdx,
                reflHitRayT,
                reflHitBary,
                reflHitO2W,
                reflMinOverlayT)
            : dxrTraceShadedHit(
                reflRay,
                FIREDODO_RAY_FLAG_SEC_OMM,
                0x01u,
                maxShadowReflSteps,
                reflStochU,
                reflHitInstId,
                reflHitPrimIdx,
                reflHitRayT,
                reflHitBary,
                reflHitO2W);

        const float linGloss = replaceSpecIndirect
            ? 1.0f
            : saturate(1.0f - max(roughness - 0.02f, 0.0f) / max(effRoughCut - 0.02f, 1e-3f));
        const float roughAtten = replaceSpecIndirect
            ? 1.0f
            : (1.0f - 0.55f * smoothstep(0.08f, max(effRoughCut, 0.12f), roughness));
        const float glossWeight = linGloss * roughAtten;
        const float mirrorScalarF0 = lerp(0.04f, 0.96f, max(effMirrorMetallic, 0.85f));
        const float mirrorScalarFresnel = mirrorScalarF0 + (1.0f - mirrorScalarF0) * fresnelPow5;
        // I6: Omit uncompensated multi-scatter boost until Smith G2/G1 single-scatter masking-shadowing
        // is included in the reflection weight (otherwise multiplying Fresnel by >1 only adds energy).
        // Rough metal shadows part of its own reflection, which the raster takes from its table.
        const float2 roughReflectance = dxrRoughReflectance(roughness, ndotv);
        const float roughMetal = tracesRoughMetal ? smoothstep(0.20f, 0.45f, roughness) : 0.0f;
        const float3 eyeCorneaFresnelRgb = float3(0.018f, 0.018f, 0.018f) + float3(0.182f, 0.182f, 0.182f) * fresnelPow5;
        const float3 nonMirrorSpecRgb = primIsEyeCornea
            ? saturate(glossWeight * eyeCorneaFresnelRgb)
            : saturate(glossWeight * lerp(nonMirrorFresnelRgb, nonMirrorF0Rgb * roughReflectance.x + roughReflectance.y, roughMetal));
        const float nonMirrorAlpha = saturate(dot(nonMirrorSpecRgb, float3(0.2126f, 0.7152f, 0.0722f)));
        const uint dxrSamplerBankBase = min(uSrvHeapFrameBase >> 15u, 2u) * 16u;
        SamplerState sClampUnbiased = SamplerDescriptorHeap[dxrSamplerBankBase + 8u];
        const float reflGeomHitT = reflGeomHit ? max(reflHitRayT, 0.0f) : maxShadowDist;
        // R84 (DXR 6.1): Analytic region water-plane hit so lakes/oceans appear in building/mirror reflections
        // even though dynamic animated water surfaces are excluded from static BLAS.
        bool reflHitWaterPlane = false;
        float reflWaterHitT = maxShadowDist;
        if (uDxrWaterParams.y > 0.5f && rayOrigin.z > (uDxrWaterParams.x + 0.02f) && reflDir.z < -1e-4f)
        {
            const float candWaterT = (uDxrWaterParams.x - rayOrigin.z) / reflDir.z;
            if (candWaterT > 0.05f && candWaterT < maxShadowDist && (!reflGeomHit || candWaterT < reflGeomHitT))
            {
                reflHitWaterPlane = true;
                reflWaterHitT = candWaterT;
            }
        }

        // The surface that the ray saw, either straight away or by way of the region water.
        bool seesSurface = reflGeomHit && !reflHitWaterPlane;
        uint seenInst = reflHitInstId;
        uint seenPrim = reflHitPrimIdx;
        float seenT = reflGeomHitT;
        float2 seenBary = reflHitBary;
        float3x4 seenO2W = reflHitO2W;
        float3 seenFrom = rayOrigin;
        float3 seenDir = reflDir;
        float seenPathT = reflGeomHitT;
        float seenConeSpread = 0.004f + roughness * roughness * 0.45f;
        float seenInWater = 0.0f;
        const float3 waterReflDir = float3(reflDir.xy, -reflDir.z);
        // Fas 3 S4: 1-bounce RT reflection on analytic water plane hits seen in mirrors/glass/glossy decks.
        if (reflHitWaterPlane && (actAsPlanarMirrorPx || roughness < 0.22f))
        {
            RayDesc waterRay;
            waterRay.Origin = rayOrigin + reflDir * reflWaterHitT + float3(0.0f, 0.0f, 0.03f);
            waterRay.Direction = waterReflDir;
            waterRay.TMin = 0.02f;
            waterRay.TMax = min(maxShadowDist, 128.0f);
            const float wStochU = detMirrorReflAlpha ? -1.0f : dxrSampleOwenSobol2D(dtid.xy, uDxrFlags.w, 10u).x;
            seesSurface = dxrTraceShadedHit(
                waterRay,
                RAY_FLAG_NONE,
                0x01u,
                maxSecondarySteps,
                wStochU,
                seenInst,
                seenPrim,
                seenT,
                seenBary,
                seenO2W);
            seenFrom = waterRay.Origin;
            seenDir = waterReflDir;
            seenPathT = reflWaterHitT + seenT;
            seenConeSpread = 0.015f + roughness * roughness * 0.85f;
            seenInWater = seesSurface ? (1.0f - smoothstep(waterRay.TMax * 0.75f, waterRay.TMax, seenT)) : 0.0f;
        }
)") + std::string(R"(
        float3 seenRgb = float3(0.0f, 0.0f, 0.0f);
        if (seesSurface)
        {
            const float3 seenPos = seenFrom + seenDir * seenT;
            float3 seenN = float3(0.0f, 0.0f, 1.0f);
            float seenRough = 0.5f;
            float seenOrmMetal = 1.0f;
            float3 seenEmTex = float3(1.0f, 1.0f, 1.0f);
            // R82 + Fas 3 S6: Crisp ray-cone footprint mip selection (keeps distant glossy reflections sharp
            // instead of over-blurring 512/1024px textures to MIP 3-4 while filtering satin cones cleanly).
            const float primaryFootprint = (2.0f / max(float(vpH), 360.0f)) * max(viewDist, 0.25f);
            const float reflConeW = primaryFootprint + seenPathT * seenConeSpread;
            const float reflMipLod = clamp(log2(max(1.0f, reflConeW * 10.0f)), 0.0f, 4.0f);
            float4 seenAlbedo = sampleDxrHitAlbedoAndNormal(
                seenInst,
                seenPrim,
                seenBary,
                seenO2W,
                reflMipLod,
                seenN,
                seenRough,
                seenOrmMetal,
                seenEmTex);
            if (dot(seenN, seenDir) > 0.0f)
            {
                seenN = -seenN;
            }
            dxrApplyWeatherSurface(seenInst, seenPos, seenN, seenAlbedo.rgb, seenRough, seenOrmMetal);
            seenRgb = dxrShadeReflectedSurface(
                seenInst,
                seenPrim,
                seenPos,
                seenN,
                seenFrom,
                max(0.015f, 0.003f * seenT),
                seenAlbedo.rgb,
                seenOrmMetal,
                seenEmTex,
                sunDir,
                maxShadowDist,
                24u,
                dtid.xy,
                2u,
                actAsPlanarMirrorPx || isSmoothMirrorPx,
                sClampUnbiased);
            // Fas 3 S6 + Dark-Scene Firefly Fix: Roughness-gated path regularization tames 1-spp glossy
            // reflection spikes (e.g. dark ceramic vases reflecting bright lampshades at midnight) while
            // keeping planar mirrors and smooth chrome (roughness <= 0.08) 100% HDR sharp. Rigged avatar
            // attachments always regularize (even at roughness <= 0.08) so glossy hairpins/jewelry never
            // emit unbounded 1-spp sparklies.
            if (!actAsPlanarMirrorPx && (roughness > 0.08f || primIsRiggedSurface))
            {
                const float regCap = lerp(8.0f, 2.5f, smoothstep(0.08f, 0.50f, roughness));
                const float effRegCap = primIsRiggedSurface
                    ? min(regCap, lerp(3.0f, 1.5f, smoothstep(0.04f, 0.45f, roughness)))
                    : regCap;
                const float shLuma = dot(seenRgb, float3(0.2126f, 0.7152f, 0.0722f));
                if (shLuma > effRegCap)
                {
                    seenRgb *= (effRegCap / shLuma);
                }
            }
        }

        const bool sawSky = !reflHitWaterPlane && !reflGeomHit;
        float3 reflBaseRgb = seenRgb;
        float reflBaseT = reflGeomHitT + 0.001f;
        if (reflHitWaterPlane)
        {
            reflHitDist = reflWaterHitT;
            reflHitDistValid = true;
            const float3 waterSky = dxrEvalSkyDomeRadiance(waterReflDir, sunDir, 0.35f, sClampUnbiased);
            const float3 hitSunRadW = max(uDxrIndirectParams.yzw, float3(0.0f, 0.0f, 0.0f));
            const float sunGlint = pow(saturate(dot(waterReflDir, sunDir)), 48.0f) * max(sunDir.z, 0.0f) * (1.0f - seenInWater);
            const float wFresnel = 0.02f + 0.98f * pow(1.0f - saturate(-reflDir.z), 5.0f);
            const float3 waterDeep = max(uDxrWaterFogColor.rgb, float3(0.005f, 0.02f, 0.035f)) *
                (0.30f + 0.70f * saturate(max(hitSunRadW.r, max(hitSunRadW.g, hitSunRadW.b))));
            reflBaseRgb = lerp(waterDeep, lerp(waterSky, seenRgb, seenInWater), saturate(wFresnel * 0.85f + 0.12f)) +
                hitSunRadW * (sunGlint * 0.85f);
            reflBaseT = reflWaterHitT + 0.001f;
        }
        else if (reflGeomHit)
        {
            reflHitDist = max(reflHitRayT, 0.0f);
            reflHitDistValid = true;
        }
        else
        {
            reflBaseRgb = dxrEvalSkyDomeRadiance(reflDir, sunDir, roughness * 5.0f, sClampUnbiased);
            reflBaseT = maxShadowDist;
        }
        const bool hasMissEnv = sawSky && (dot(reflBaseRgb, reflBaseRgb) > 1e-5f);
        const float3 reflSeenRgb = (detMirrorReflAlpha && reflMinOverlayT <= reflBaseT)
            ? dxrCompositeMirrorAlphaOverlays(reflRay, reflBaseT, reflBaseRgb, sunDir, vpH, viewDist, dtid.xy, detMirrorMaxOverlays, reflMinOverlayT)
            : reflBaseRgb;

        // Paket 5: On DXR ray miss for active mirrors, reflect clean sky/probe cubemap at full weight (0.92)
        // instead of 0.10 fall-through that leaked mismatched raster planar mirrors when turning the camera.
        const float missScale = actAsPlanarMirrorPx
                ? 0.98f
                : (replaceSpecIndirect
                    ? (hasMissEnv ? 1.0f : 0.0f)
                    : (isSmoothMirrorPx ? (hasMissEnv ? 0.10f : 0.0f) : 0.25f));
        float reflWeight = 0.0f;
        float3 reflTint = float3(0.0f, 0.0f, 0.0f);
        if (actAsPlanarMirrorPx)
        {
            const float mirrorSmoothW = 1.0f - smoothstep(0.06f, 0.12f, roughness);
            const float baseMirW = max(saturate(glossWeight * mirrorScalarFresnel), 0.98f * mirrorSmoothW);
            const float mirW = sawSky ? saturate(missScale * glossWeight * mirrorScalarFresnel) : baseMirW;
            reflWeight = isMetallicTexturedMirrorPx ? saturate(mirW * mirTexturedTintPeak) : mirW;
            reflTint = isMetallicTexturedMirrorPx ? (mirW * mirTexturedTintRgb) : reflWeight.xxx;
        }
        else
        {
            float specScale = 1.0f;
            if (sawSky)
            {
                // An empty probe must not darken the surface, unless something see-through was in the way.
                specScale = (replaceSpecIndirect && !hasMissEnv && detMirrorReflAlpha)
                    ? ((dot(reflSeenRgb, reflSeenRgb) > 1e-6f) ? 1.0f : 0.0f)
                    : missScale;
            }
            if (primIsEyeCornea)
            {
                // Preserve deep dark brown irises in shadow: tame broad unoccluded sky dome haze when the
                // eye is shaded while keeping bright pinpoint window/lamp/sun catchlights crisp and vivid.
                const float eyeShadowVis = traceSunShadows ? shadowVis : saturate(dot(worldN, sunDir) * 4.0f);
                const float eyeReflLuma = dot(max(reflSeenRgb, 0.0f), float3(0.2126f, 0.7152f, 0.0722f));
                const float eyeBrightCatch = smoothstep(2.4f, 6.0f, eyeReflLuma);
                const float eyeShadowScale = sawSky
                    ? lerp(0.24f, 1.0f, max(eyeShadowVis, eyeBrightCatch))
                    : lerp(0.45f, 1.0f, max(eyeShadowVis, eyeBrightCatch));
                specScale *= eyeShadowScale;
            }
            reflWeight = saturate(specScale * nonMirrorAlpha);
            reflTint = saturate(specScale * nonMirrorSpecRgb);
        }
        const float encodedAlpha = (primIsEyeCornea || (isEyeSharpReflPx && reflWeight < 0.05f))
            ? -max(reflWeight, 1e-4f)
            : reflWeight;
        reflColor = float4(reflSeenRgb * reflTint, encodedAlpha);
    }
)") + std::string(R"(
    if (writeRrGuides)
    {
        float3 rrDiffuse = max(sharedPrimRawAlbedo, float3(0.0f, 0.0f, 0.0f)) * (1.0f - sharedPrimMetallic);
        float3 rrF0 = primIsEyeCornea
            ? float3(0.018f, 0.018f, 0.018f)
            : lerp(float3(0.04f, 0.04f, 0.04f), max(sharedPrimRawAlbedo, float3(0.0f, 0.0f, 0.0f)), sharedPrimMetallic);
        if (actAsPlanarMirrorPx)
        {
            if (isMetallicTexturedMirrorPx)
            {
                rrF0 = mirTexturedTintRgb;
                rrDiffuse = max(sharedPrimRawAlbedo, float3(0.0f, 0.0f, 0.0f)) * (1.0f - gbufAuthoredMetal);
            }
            else
            {
                rrF0 = max(rrF0, float3(0.88f, 0.88f, 0.90f));
                rrDiffuse *= 0.08f;
            }
        }
        else
        {
            const float3 emGuide = sharedPrimEmissive / (1.0f + sharedPrimEmissive);
            rrDiffuse = clamp(
                max(rrDiffuse + emGuide, float3(0.04f, 0.04f, 0.04f) * (1.0f - sharedPrimMetallic)),
                0.0f,
                1.0f);
        }
        const float2 AB = dxrRoughReflectance(roughness, ndotv);
        const float3 rrSpecular = max(rrF0 * AB.x + AB.y, float3(0.0f, 0.0f, 0.0f));

        RWTexture2D<float4> uRrDiff = ResourceDescriptorHeap[uSrvHeapFrameBase + 8235u];
        RWTexture2D<float4> uRrSpec = ResourceDescriptorHeap[uSrvHeapFrameBase + 8236u];
        RWTexture2D<float4> uRrNorm = ResourceDescriptorHeap[uSrvHeapFrameBase + 8237u];
        // Tag rigged avatar/hair surfaces in unused guide alpha (1.0=static, 0.75=rigged, 0.5=rigged cutout)
        // so temporal denoising applies strict relative firefly clamping on hair/attachments without
        // disturbing static-world dark-club sparse lighting convergence.
        const float rrRigTag = primIsRiggedCutout ? 0.5f : (primIsRiggedSurface ? 0.75f : 1.0f);
        uRrDiff[dtid.xy] = float4(rrDiffuse, rrRigTag);
        uRrSpec[dtid.xy] = float4(rrSpecular, primIsEyeCornea ? 1.0f : rrRigTag);
        uRrNorm[dtid.xy] = float4(worldN, roughness);
    }
)") + std::string(R"(
    // 3. 1-Bounce Indirect Diffuse Lighting (1-ray Owen-Sobol cosine-hemisphere + 6-step shadow)
    // Phase 2 (ReBLUR): When splitDiffGiActive is enabled, write PURE demodulated diffuse irradiance
    // into uDiffGiOut (slot 8221u) so glossy floors get BOTH denoised specular reflections AND
    // albedo-preserving demodulated diffuse GI simultaneously.
    float4 diffGiOut = float4(0.0f, 0.0f, 0.0f, 0.0f);
    RestirGiReservoir giInitRes = (RestirGiReservoir)0;
    const float diffGiReflCut = splitDiffGiActive ? 0.94f : 0.90f;
    // Full metal scatters no light, so a bounce ray would be wasted on it.
    const bool isFullMetal = tracedReflRay && tracesRoughMetal && gbufAuthoredMetal >= 0.99f;
    if (uDxrIndirectParams.x > 0.0f && !actAsPlanarMirrorPx && !isFullMetal && sharedPrimHit && abs(reflColor.a) < diffGiReflCut)
    {
        if (splitDiffGiActive)
        {
            // Mark valid traced diffuse sample (0 irradiance on sky miss averages accurately with hits).
            diffGiOut = float4(0.0f, 0.0f, 0.0f, firedodoAlphaOfDarkSteps(0.0f));
        }
        const float3 baseRawAlb = sharedPrimRawAlbedo;
        const float3 primaryAlbedo = baseRawAlb * (1.0f - sharedPrimMetallic);

        const float3 upRef = (abs(worldN.z) < 0.999f) ? float3(0.0f, 0.0f, 1.0f) : float3(1.0f, 0.0f, 0.0f);
        const float3 tangent = normalize(cross(upRef, worldN));
        const float3 bitangent = cross(worldN, tangent);

        const float bounceMaxDist = min(maxShadowDist, 64.0f);
        const bool needSunShadowOnBounce = max(uDxrIndirectParams.y, max(uDxrIndirectParams.z, uDxrIndirectParams.w)) > 1e-4f;
)") + std::string(R"(
        // Wildfire R153 (PT Steg 1C): Spatiotemporal Owen-scrambled 2D Sobol cosine-hemisphere sampling.
        const DxrAirGuide lightGuide = dxrAirGuideAt(hitWorldPos, worldN);
        const bool aimBounce = lightGuide.share > 0.0f && ((dtid.x ^ dtid.y ^ uDxrFlags.w) & 1u) != 0u;
        // Aimed rays and the others take turns, so each kind counts its own samples.
        const float2 xiBounce = dxrSampleOwenSobol2D(
            dtid.xy, (lightGuide.share > 0.0f) ? (uDxrFlags.w >> 1u) : uDxrFlags.w, aimBounce ? 48u : 1u);
        const float u1 = clamp(xiBounce.x, 0.001f, 0.999f);
        const float u2 = xiBounce.y;
        const float r = sqrt(u1);
        const float phi = 6.2831853f * u2;
        float sPhi = 0.0f;
        float cPhi = 1.0f;
        sincos(phi, sPhi, cPhi);
        const float zCos = sqrt(max(1.0f - u1, 0.0f));
        const float3 cosineDir = normalize(tangent * (r * cPhi) + bitangent * (r * sPhi) + worldN * zCos);
        float bounceWeight;
        const float3 bounceDir = dxrAimBounce(lightGuide, worldN, cosineDir, aimBounce, xiBounce, bounceWeight);

        // Never shrink close-up rigged cutout bounce clearance below solid rigged clearance (4.5cm/3.0cm),
        // or stacked hair cards trap close-up GI rays inside the hair volume and turn matte charcoal.
        const float rigCutBounceBias = clamp(viewDist * 0.035f, 0.045f, 0.075f);
        const float rigCutBounceTMin = clamp(viewDist * 0.025f, 0.030f, 0.050f);
        const float3 bounceOrig = primIsRiggedSurface
            ? (hitWorldPos + worldN * max(normalBias, primIsRiggedCutout ? rigCutBounceBias : 0.045f))
            : rayOrigin;
        RayDesc bounceRay;
        bounceRay.Origin = bounceOrig;
        bounceRay.Direction = bounceDir;
        // The ray starts clear of its own surface, so it has to count whatever comes next. Leaving out the first
        // 15 mm let it pass through the ceiling wherever a wall meets it, and the sky drew a light line there.
        bounceRay.TMin = primIsRiggedSurface ? (primIsRiggedCutout ? rigCutBounceTMin : 0.03f) : 0.0005f;
        bounceRay.TMax = bounceMaxDist;

        uint bInstId = 0u;
        uint bPrimIdx = 0u;
        float bHitT = bounceMaxDist;
        float2 bBary = float2(0.0f, 0.0f);
        float3x4 bO2W = (float3x4)0;
        const float b1StochU = dxrSampleOwenSobol2D(dtid.xy, uDxrFlags.w, 7u).x;
        if (dxrTraceShadedHit(
                bounceRay,
                FIREDODO_RAY_FLAG_SEC_OMM,
                0x01u,
                maxBounceSteps,
                b1StochU,
                bInstId,
                bPrimIdx,
                bHitT,
                bBary,
                bO2W))
        {
            const float3 bHitPos = bounceOrig + bounceDir * bHitT;
            float3 bHitN = float3(0.0f, 0.0f, 1.0f);
            float bHitRough = 0.5f;
            float bOrmMetalScale = 1.0f;
            float3 bEmTexRgb = float3(1.0f, 1.0f, 1.0f);
            const float bounceMipLod = clamp(log2(max(1.0f, bHitT * 2.5f)), 1.0f, 6.0f);
            float4 bAlbedo = sampleDxrHitAlbedoAndNormal(
                bInstId,
                bPrimIdx,
                bBary,
                bO2W,
                bounceMipLod,
                bHitN,
                bHitRough,
                bOrmMetalScale,
                bEmTexRgb,
                false,
                true);
            if (dot(bHitN, bounceDir) > 0.0f)
            {
                bHitN = -bHitN;
            }
            dxrApplyWeatherSurface(bInstId, bHitPos, bHitN, bAlbedo.rgb, bHitRough, bOrmMetalScale);
            float4 bExtras = float4(0.0f, 0.0f, 0.0f, 0.0f);
            if ((uDxrFlags.z & 1u) != 0u && bInstId < uInstanceCount)
            {
                StructuredBuffer<float4> gInstanceHdrExtras = ResourceDescriptorHeap[uSrvHeapFrameBase + 8231u];
                bExtras = gInstanceHdrExtras[resolveDxrHitMetaIndex(bInstId, bPrimIdx)];
            }
            const bool bSelfLit = dxrHitIsSelfLit(bInstId, bPrimIdx);
            const float3 bDiffuse = bSelfLit
                ? float3(0.0f, 0.0f, 0.0f)
                : (max(bAlbedo.rgb, 0.0f) * (1.0f - saturate(bExtras.w * bOrmMetalScale) * 0.85f));
            // Hue-preserving peak cap on bounce-1 authored emissive: uniform peak scaling preserves exact
            // hue (avoids desaturating purple/cyan/magenta neon to white). Under ReSTIR GI, resampling
            // handles glowing signs/LED walls/floors cleanly, so lift the authored emissive cap (0.75 -> 2.4)
            // and drop the extra non-physical dxrGlowReachFade attenuation while keeping legacy fullbright
            // (bSelfLit) strictly capped at 0.75 + reach-faded so SL club walls never flood dark rooms.
            const float3 bEmRaw = max(bExtras.xyz, 0.0f) * bEmTexRgb;
            const float bEmPeak = max(bEmRaw.r, max(bEmRaw.g, bEmRaw.b));
            const float bEmMaxPeak = restirGiActive ? 2.4f : 0.75f;
            const float3 bEmissive = (bEmPeak > bEmMaxPeak) ? (bEmRaw * (bEmMaxPeak / bEmPeak)) : bEmRaw;
            // The stand-in lamps of glowing signs carry most of their light beyond 2.4 m, so take that share away here.
            const float emMisWeight = (uDxrWaterParams.w > 0.5f && bEmPeak > 1e-4f)
                ? dxrGlowShareLeftForBounce(bHitPos, hitWorldPos, bHitT)
                : 1.0f;
            const float bGlowReachFade = ptReplaceIndirect ? dxrGlowReachFade(bHitT) : 1.0f;
            const float bAuthEmDistAtten = restirGiActive ? 1.0f : bGlowReachFade;
            const float bSelfLitDistAtten = bGlowReachFade;
            const float3 bSelfLitOut = (bSelfLit ? dxrSelfLitRadiance(bAlbedo.rgb) : float3(0.0f, 0.0f, 0.0f));
            const float3 bSentOut = bEmissive * (emMisWeight * bAuthEmDistAtten) + bSelfLitOut * bSelfLitDistAtten;
            const float distAtten = ptReplaceIndirect ? 1.0f : (1.0f / (1.0f + 0.045f * bHitT * bHitT));
            const float bNdotL = max(dot(bHitN, sunDir), 0.0f);
            const bool bHasDiffuse = dot(bDiffuse, bDiffuse) > 1e-4f;
            float bShadowVis = 0.0f;
            if (bNdotL > 0.0f && needSunShadowOnBounce && bHasDiffuse)
            {
                bShadowVis = 1.0f;
                RayDesc bShadowRay;
                bShadowRay.Origin = bHitPos + bHitN * max(0.015f, 0.003f * bHitT);
                bShadowRay.Direction = sunDir;
                bShadowRay.TMin = 0.010f;
                bShadowRay.TMax = maxShadowDist;

                FIREDODO_RAYQUERY rqBounceShadow;
                rqBounceShadow.TraceRayInline(
                    gSceneTlas,
                    RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | FIREDODO_RAY_FLAG_SEC_OMM,
                    0x02u,
                    bShadowRay);
                uint bsSteps = 0u;
                const float bsStochU = dxrSampleOwenSobol2D(dtid.xy, uDxrFlags.w, 9u).y;
                while (rqBounceShadow.Proceed() && bsSteps < maxBounceSteps)
                {
                    ++bsSteps;
                    if (rqBounceShadow.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE)
                    {
                        if (evaluateDxrCandidateAlphaPassed(
                                rqBounceShadow.CandidateInstanceID(),
                                rqBounceShadow.CandidatePrimitiveIndex(),
                                rqBounceShadow.CandidateTriangleBarycentrics(),
                                rqBounceShadow.CandidateObjectToWorld3x4(),
                                frac(bsStochU + float(bsSteps) * 0.61803399f)))
                        {
                            rqBounceShadow.CommitNonOpaqueTriangleHit();
                        }
                    }
                }
                if (rqBounceShadow.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
                {
                    bShadowVis = 0.0f;
                }
            }
            const float3 bPunctual = bHasDiffuse
                ? evaluateDxrPunctualLightsAtHit(bHitPos, bHitN, 24u, dtid.xy, uDxrFlags.w, 3u)
                : float3(0.0f, 0.0f, 0.0f);
            const float3 bDirectIrrad = uDxrIndirectParams.yzw * (bNdotL * bShadowVis) + bPunctual * 0.85f;
            float3 bIndirect2 = float3(0.0f, 0.0f, 0.0f);
)") + std::string(R"(
            const float mbScale = clamp(uDxrMultiBounceParams.w, 0.0f, 1.5f);
            bool nrcIsTrainPixel = false;
            if (nrcActive && multiBounceActive && bHasDiffuse)
            {
                const uint nrcBlocksX = (vpW + 7u) >> 3u;
                const uint nrcBlocksY = (vpH + 7u) >> 3u;
                const uint nrcTotalBlocks = max(nrcBlocksX * nrcBlocksY, 1u);
                uint nrcBlockStride = max(1u, nrcTotalBlocks / 200u);
                nrcBlockStride |= 1u;
                if ((nrcBlockStride % 73u) == 0u) { nrcBlockStride += 2u; }
                if ((nrcBlockStride % 151u) == 0u) { nrcBlockStride += 2u; }
                const uint nrcBx = dtid.x >> 3u;
                const uint nrcBy = dtid.y >> 3u;
                nrcIsTrainPixel = (((nrcBx * 73u + nrcBy * 151u + uDxrRadCacheParams.w) % nrcBlockStride) == 0u);
            }
            const bool traceBounce2Now = multiBounceActive && bHasDiffuse && (!nrcActive || nrcWarmup || nrcIsTrainPixel);
            if (traceBounce2Now)
            {
                const float3 bUp = (abs(bHitN.z) < 0.999f) ? float3(0.0f, 0.0f, 1.0f) : float3(1.0f, 0.0f, 0.0f);
                const float3 bT = normalize(cross(bUp, bHitN));
                const float3 bB = cross(bHitN, bT);
                const float2 xiB2 = dxrSampleOwenSobol2D(dtid.xy, uDxrFlags.w, 4u);
                const float b2U1 = clamp(xiB2.x, 0.001f, 0.999f);
                const float b2R = sqrt(b2U1);
                const float b2Phi = 6.2831853f * xiB2.y;
                float b2S = 0.0f;
                float b2C = 1.0f;
                sincos(b2Phi, b2S, b2C);
                const float b2Z = sqrt(max(1.0f - b2U1, 0.0f));
                const float3 b2Dir = normalize(bT * (b2R * b2C) + bB * (b2R * b2S) + bHitN * b2Z);

                RayDesc b2Ray;
                b2Ray.Origin = bHitPos + bHitN * max(0.020f, 0.004f * bHitT);
                b2Ray.Direction = b2Dir;
                b2Ray.TMin = 0.0005f; // as above
                b2Ray.TMax = min(bounceMaxDist, 48.0f);

                uint b2InstId = 0u;
                uint b2PrimIdx = 0u;
                float b2HitT = b2Ray.TMax;
                float2 b2Bary = float2(0.0f, 0.0f);
                float3x4 b2O2W = (float3x4)0;
                const uint maxB2Steps = min(maxBounceSteps, 4u);
                const float b2StochU = dxrSampleOwenSobol2D(dtid.xy, uDxrFlags.w, 8u).x;
                if (dxrTraceShadedHit(
                        b2Ray,
                        FIREDODO_RAY_FLAG_SEC_OMM,
                        0x01u,
                        maxB2Steps,
                        b2StochU,
                        b2InstId,
                        b2PrimIdx,
                        b2HitT,
                        b2Bary,
                        b2O2W))
                {
                    const float3 b2HitPos = b2Ray.Origin + b2Dir * b2HitT;
                    float3 b2HitN = float3(0.0f, 0.0f, 1.0f);
                    float b2HitRough = 0.5f;
                    float b2OrmMetalScale = 1.0f;
                    float3 b2EmTexRgb = float3(1.0f, 1.0f, 1.0f);
                    const float b2MipLod = clamp(log2(max(1.0f, b2HitT * 3.5f)), 2.0f, 6.0f);
                    float4 b2Albedo = sampleDxrHitAlbedoAndNormal(
                        b2InstId,
                        b2PrimIdx,
                        b2Bary,
                        b2O2W,
                        b2MipLod,
                        b2HitN,
                        b2HitRough,
                        b2OrmMetalScale,
                        b2EmTexRgb,
                        false,
                        true);
                    if (dot(b2HitN, b2Dir) > 0.0f)
                    {
                        b2HitN = -b2HitN;
                    }
                    dxrApplyWeatherSurface(b2InstId, b2HitPos, b2HitN, b2Albedo.rgb, b2HitRough, b2OrmMetalScale);
                    float4 b2Extras = float4(0.0f, 0.0f, 0.0f, 0.0f);
                    if ((uDxrFlags.z & 1u) != 0u && b2InstId < uInstanceCount)
                    {
                        StructuredBuffer<float4> gInstanceHdrExtras2 = ResourceDescriptorHeap[uSrvHeapFrameBase + 8231u];
                        b2Extras = gInstanceHdrExtras2[resolveDxrHitMetaIndex(b2InstId, b2PrimIdx)];
                    }
                    // Energy-conserving albedo cap <= 0.82 guarantees infinite-bounce cache recursion never diverges.
                    const bool b2SelfLit = dxrHitIsSelfLit(b2InstId, b2PrimIdx);
                    const float3 b2Diffuse = b2SelfLit
                        ? float3(0.0f, 0.0f, 0.0f)
                        : min(
                            max(b2Albedo.rgb, 0.0f) * (1.0f - saturate(b2Extras.w * b2OrmMetalScale) * 0.85f),
                            float3(0.82f, 0.82f, 0.82f));
                    const float3 b2AuthEmRaw = max(b2Extras.xyz, 0.0f) * b2EmTexRgb;
                    const float b2AuthEmPeak = max(b2AuthEmRaw.r, max(b2AuthEmRaw.g, b2AuthEmRaw.b));
                    const float b2EmMaxPeak = restirGiActive ? 1.8f : 0.75f;
                    const float3 b2AuthEmissive = (b2AuthEmPeak > b2EmMaxPeak) ? (b2AuthEmRaw * (b2EmMaxPeak / b2AuthEmPeak)) : b2AuthEmRaw;
                    const float3 b2SelfLitOut = (b2SelfLit ? dxrSelfLitRadiance(b2Albedo.rgb) : float3(0.0f, 0.0f, 0.0f));
                    float3 b2Irrad = float3(0.0f, 0.0f, 0.0f);
                    if (!b2SelfLit && dot(b2Diffuse, b2Diffuse) > 1e-4f)
                    {
                        float4 b2Cache = float4(0.0f, 0.0f, 0.0f, 0.0f);
                        if (nrcActive)
                        {
                            const float nrcB2Conf = saturate(float(uDxrRadCacheParams.y) * (1.0f / 16.0f));
                            const float3 nrcTot = (nrcB2Conf > 0.01f) ? dxrNrcInfer(b2HitPos, b2HitN, true) : float3(0.0f, 0.0f, 0.0f);
                            b2Cache = float4(nrcTot, nrcB2Conf);
                        }
                        else if (radCacheActive)
                        {
                            b2Cache = dxrRadCacheLookup(b2HitPos, b2HitN, uDxrCameraOriginAndRoughCut.xyz);
                        }
                        b2Irrad = b2Cache.rgb;
                        if (b2Cache.a < 0.99f)
                        {
                            // Phase 2 (F15) + Indoor Cold-Cell Stability: Bootstrap cold bounce-2 cache cells
                            // from the hardware-trilinear AirLight grid first (independent of Room Light slider)
                            // so dim indoor rooms never inject bright outdoor sky spikes while panning.
                            float b2AirReach = 0.0f;
                            const float4 b2Air = dxrAirLightForReflectedPoint(b2HitPos, b2HitN, bHitPos, b2AirReach);
                            float3 b2Bootstrap = float3(0.0f, 0.0f, 0.0f);
                            if (b2Air.a > 0.0f)
                            {
                                b2Bootstrap = b2Air.rgb;
                            }
                            else
                            {
                                const uint b2ColdSamplerBank = min(uSrvHeapFrameBase >> 15u, 2u) * 16u;
                                SamplerState sB2ColdClamp = SamplerDescriptorHeap[b2ColdSamplerBank + 8u];
                                b2Bootstrap = dxrEvalSkyEnvironmentIrradiance(b2HitN, sB2ColdClamp, 1.5f);
                            }
                            if (b2Cache.a < 0.25f && uDxrRestirParams0.x > 0.5f)
                            {
                                b2Bootstrap += evaluateDxrPunctualLightsAtHit(b2HitPos, b2HitN, 8u, dtid.xy, uDxrFlags.w, 5u) * 0.75f;
                            }
                            b2Irrad = lerp(b2Bootstrap, b2Cache.rgb, saturate(b2Cache.a));
                        }
                    }
                    const float b2GlowReachFade = ptReplaceIndirect ? dxrGlowReachFade(b2HitT) : 1.0f;
                    const float b2AuthEmDistAtten = restirGiActive ? 1.0f : b2GlowReachFade;
                    const float b2SelfLitDistAtten = b2GlowReachFade;
                    const float b2DistAtten = ptReplaceIndirect ? 1.0f : (1.0f / (1.0f + 0.006f * b2HitT * b2HitT));
                    float3 b2Rad = (b2Diffuse * b2Irrad + b2AuthEmissive * b2AuthEmDistAtten + b2SelfLitOut * b2SelfLitDistAtten) * b2DistAtten;
                    const float b2Luma = dot(b2Rad, float3(0.2126f, 0.7152f, 0.0722f));
                    const float maxB2Luma = restirGiActive ? 3.5f : 2.5f;
                    if (b2Luma > maxB2Luma)
                    {
                        b2Rad *= (maxB2Luma / b2Luma);
                    }
                    bIndirect2 = b2Rad;
                }
                else
                {
                    const uint b2SamplerBank = min(uSrvHeapFrameBase >> 15u, 2u) * 16u;
                    SamplerState sB2Clamp = SamplerDescriptorHeap[b2SamplerBank + 8u];
                    const float3 b2Sky = dxrEvalSkyEnvironmentIrradiance(b2Dir, sB2Clamp, 2.2f);
                    bIndirect2 = min(b2Sky * 0.85f, float3(1.8f, 1.8f, 1.8f));
                }

                if (nrcIsTrainPixel)
                {
                    const float3 trainTargetTotal = bDirectIrrad + bIndirect2 * min(mbScale, 1.0f);
                    dxrNrcAppendSample(bHitPos, bHitN, bIndirect2, trainTargetTotal);
                    if (!nrcWarmup)
                    {
                        // Shade training blocks with the same smooth NRC query as neighbors to prevent 8x8 block seams.
                        bIndirect2 = dxrNrcInfer(bHitPos, bHitN, false);
                    }
                }
            }
)") + std::string(R"(
            else if (nrcActive && multiBounceActive && bHasDiffuse && mbScale > 1e-4f)
            {
                // Steady-state NRC (~99.5% of warps): skip bounce-2 raytrace and evaluate continuous multi-bounce GI.
                bIndirect2 = dxrNrcInfer(bHitPos, bHitN, false);
            }
            else if (ptReplaceIndirect && bHasDiffuse)
            {
                // I13: In Tier 2 (PT Direct, 1-bounce) where bounce-2 tracing is disabled, approximate
                // multi-bounce fill at the bounce-1 hit, so dark interiors without direct light do not
                // collapse to the ambient floor.
                const uint b1SamplerBank = min(uSrvHeapFrameBase >> 15u, 2u) * 16u;
                SamplerState sB1Clamp = SamplerDescriptorHeap[b1SamplerBank + 8u];
                bIndirect2 = dxrLaterLight(bHitPos, bHitN, hitWorldPos, sB1Clamp);
            }
            const float3 bTotalIrrad = bDirectIrrad + bIndirect2 * mbScale;
            if (radCacheActive)
            {
                const bool lowResViewport = (vpW * vpH) <= 65536u;
                if (lowResViewport || (((dtid.x ^ dtid.y ^ uDxrRadCacheParams.w) & 3u) == 0u))
                {
                    dxrRadCacheAccumulate(bHitPos, bHitN, uDxrCameraOriginAndRoughCut.xyz, bTotalIrrad);
                }
            }
            const float3 bounceRad = (bDiffuse * bTotalIrrad + bSentOut) * distAtten;
            const float bounceLuma = dot(bounceRad, float3(0.2126f, 0.7152f, 0.0722f));
            const float maxBounceLuma = primIsRiggedCutout ? 1.8f : (primIsRiggedSurface ? 2.6f : (restirGiActive ? 6.0f : 3.5f));
            float3 clampedBounceRad = (bounceLuma > maxBounceLuma) ? (bounceRad * (maxBounceLuma / bounceLuma)) : bounceRad;
            if (primIsRiggedSurface && ptReplaceIndirect && splitDiffGiActive)
            {
                const bool bHitRiggedSelf =
                    (bInstId < uInstanceCount) && (gInstanceMeta[bInstId].vbArenaKind == 2u) && (bHitT < 0.55f);
                const uint rigSamplerBank = min(uSrvHeapFrameBase >> 15u, 2u) * 16u;
                SamplerState sRigClamp = SamplerDescriptorHeap[rigSamplerBank + 8u];
                clampedBounceRad = dxrAvatarFillLight(clampedBounceRad, rayOrigin, worldN, bHitRiggedSelf, sRigClamp);
            }
            const float3 bounceRadNoWeight = clampedBounceRad;
            clampedBounceRad *= bounceWeight;
            if (restirGiActive)
            {
                const uint aroundSamplerBank = min(uSrvHeapFrameBase >> 15u, 2u) * 16u;
                SamplerState sAroundClamp = SamplerDescriptorHeap[aroundSamplerBank + 8u];
                const float darkSteps = dxrDarkSteps(
                    bTotalIrrad + bSentOut, dot(dxrRasterAmbient(worldN, sAroundClamp), float3(0.2126f, 0.7152f, 0.0722f)));
                const float3 bHitCamRel = bHitPos - uDxrCameraOriginAndRoughCut.xyz;
                const float3 primCamRel = hitWorldPos - uDxrCameraOriginAndRoughCut.xyz;
                const bool fitsLocal = max(abs(bHitCamRel.x), max(abs(bHitCamRel.y), abs(bHitCamRel.z))) <= 127.5f;
                const float3 vHit = bHitCamRel - primCamRel;
                const float vHitLenSq = dot(vHit, vHit);
                const float3 dirForCos = (fitsLocal && vHitLenSq > 1e-6f) ? (vHit * rsqrt(vHitLenSq)) : bounceDir;
                const float bCosMin = primIsRiggedSurface ? 0.18f : 0.015f;
                const float bMaxInitW = primIsRiggedCutout ? 6.0f : (primIsRiggedSurface ? 10.0f : 256.0f);
                const float bCos = max(dot(worldN, dirForCos), bCosMin);
                const float bLuma = dot(bounceRadNoWeight, float3(0.2126f, 0.7152f, 0.0722f));
                float3 storeN = bHitN;
                if (fitsLocal)
                {
                    const float backDot = dot(storeN, -dirForCos);
                    if (backDot < 0.03f)
                    {
                        storeN = normalize(storeN - dirForCos * (0.03f - backDot));
                    }
                }
                giInitRes.hitPosCamRel = bHitCamRel;
                giInitRes.hitN = fitsLocal ? storeN : bounceDir;
                giInitRes.radiance = bounceRadNoWeight;
                giInitRes.W = (bLuma > 1e-6f) ? min(bounceWeight / bCos, bMaxInitW) : 0.0f;
                giInitRes.M = 1u;
                giInitRes.freshThisFrame = true;
                giInitRes.darkSteps = clamp(darkSteps * bounceWeight, -4.0f, 20.0f);
                giInitRes.kind = fitsLocal ? kRestirGiKindLocal : kRestirGiKindFar;
                giInitRes.farHitT = bHitT;
            }
            else if (splitDiffGiActive)
            {
                const uint aroundSamplerBank = min(uSrvHeapFrameBase >> 15u, 2u) * 16u;
                SamplerState sAroundClamp = SamplerDescriptorHeap[aroundSamplerBank + 8u];
                const float darkSteps = dxrDarkSteps(
                    bTotalIrrad + bSentOut, dot(dxrRasterAmbient(worldN, sAroundClamp), float3(0.2126f, 0.7152f, 0.0722f)));
                diffGiOut = float4(
                    rrBypassDiffModulate ? (primaryAlbedo * clampedBounceRad) : clampedBounceRad,
                    firedodoAlphaOfDarkSteps(darkSteps * bounceWeight));
            }
            else
            {
                const float3 indirectRgb = primaryAlbedo * clampedBounceRad;
                reflColor.rgb += indirectRgb * (1.0f - saturate(abs(reflColor.a)));
            }
        }
        else
        {
            bool hitAnalyticWater = false;
            if (uDxrWaterParams.y > 0.5f && bounceOrig.z > (uDxrWaterParams.x + 0.02f) && bounceDir.z < -0.02f)
            {
                // R84 (DXR 6.1): Analytic water-plane indirect bounce for docks, bridges, and lakeside surfaces.
                const float bWaterT = (uDxrWaterParams.x - bounceOrig.z) / bounceDir.z;
                if (bWaterT > 0.05f && bWaterT < bounceMaxDist)
                {
                    hitAnalyticWater = true;
                    const float distAttenW = ptReplaceIndirect ? 1.0f : (1.0f / (1.0f + 0.045f * bWaterT * bWaterT));
                    const float3 waterSun = max(uDxrIndirectParams.yzw, float3(0.0f, 0.0f, 0.0f)) * max(sunDir.z, 0.0f);
                    const float3 waterRad = max(uDxrWaterFogColor.rgb, float3(0.008f, 0.03f, 0.05f)) * (waterSun * 0.65f + float3(0.06f, 0.09f, 0.12f)) * distAttenW;
                    const float3 waterRadNoWeight = min(waterRad, float3(1.5f, 1.5f, 1.5f));
                    const float3 waterBounceRgb = waterRadNoWeight * bounceWeight;
                    if (restirGiActive)
                    {
                        const float3 wHitCamRel = (bounceOrig + bounceDir * bWaterT) - uDxrCameraOriginAndRoughCut.xyz;
                        const float3 primCamRel = hitWorldPos - uDxrCameraOriginAndRoughCut.xyz;
                        const bool fitsLocal = max(abs(wHitCamRel.x), max(abs(wHitCamRel.y), abs(wHitCamRel.z))) <= 127.5f;
                        const float3 vHit = wHitCamRel - primCamRel;
                        const float vHitLenSq = dot(vHit, vHit);
                        const float3 dirForCos = (fitsLocal && vHitLenSq > 1e-6f) ? (vHit * rsqrt(vHitLenSq)) : bounceDir;
                        const float wCos = max(dot(worldN, dirForCos), primIsRiggedSurface ? 0.18f : 0.015f);
                        const float wLuma = dot(waterRadNoWeight, float3(0.2126f, 0.7152f, 0.0722f));
                        giInitRes.hitPosCamRel = wHitCamRel;
                        giInitRes.hitN = fitsLocal ? float3(0.0f, 0.0f, 1.0f) : bounceDir;
                        giInitRes.radiance = waterRadNoWeight;
                        giInitRes.W = (wLuma > 1e-6f) ? min(bounceWeight / wCos, primIsRiggedSurface ? 10.0f : 256.0f) : 0.0f;
                        giInitRes.M = 1u;
                        giInitRes.freshThisFrame = true;
                        giInitRes.darkSteps = 0.0f;
                        giInitRes.kind = fitsLocal ? kRestirGiKindLocal : kRestirGiKindFar;
                        giInitRes.farHitT = bWaterT;
                    }
                    else if (splitDiffGiActive)
                    {
                        diffGiOut = float4(
                            rrBypassDiffModulate ? (primaryAlbedo * waterBounceRgb) : waterBounceRgb, firedodoAlphaOfDarkSteps(0.0f));
                    }
                    else
                    {
                        reflColor.rgb += primaryAlbedo * waterBounceRgb * (1.0f - saturate(abs(reflColor.a)));
                    }
                }
            }
)") + std::string(R"(
            // I4: Downward misses above water whose analytic plane hit exceeds bounceMaxDist
            // (e.g. skyboxes and elevated platforms) must fall through to the probe/sky miss branch.
            if (!hitAnalyticWater && splitDiffGiActive)
            {
                float3 skyMissRadNoWeight = float3(0.0f, 0.0f, 0.0f);
                if (ptReplaceIndirect)
                {
                    // Phase 2 (F1) + I14: Bounce-1 sky miss uses unified raster-parity sky/probe irradiance
                    // lerp(amblit, irrProbe * probeAmbScale, min(probeAmbScale, 1.0)) so legacy
                    // skies under RenderSkyAutoAdjustLegacy=1 (probeAmbScale=0.01) keep full sky GI.
                    const uint bmSamplerBank = min(uSrvHeapFrameBase >> 15u, 2u) * 16u;
                    SamplerState sBmClamp = SamplerDescriptorHeap[bmSamplerBank + 8u];
                    skyMissRadNoWeight = dxrEvalSkyEnvironmentIrradiance(bounceDir, sBmClamp, 2.5f);
                    if (primIsRiggedSurface)
                    {
                        const float3 rigSkyWrap = dxrEvalSkyEnvironmentIrradiance(worldN, sBmClamp, 2.0f);
                        skyMissRadNoWeight = max(skyMissRadNoWeight, rigSkyWrap * 0.60f);
                    }
                }
                if (restirGiActive)
                {
                    const float skyCos = max(dot(worldN, bounceDir), primIsRiggedSurface ? 0.18f : 0.015f);
                    const float skyLuma = dot(skyMissRadNoWeight, float3(0.2126f, 0.7152f, 0.0722f));
                    giInitRes.hitPosCamRel = float3(0.0f, 0.0f, 0.0f);
                    giInitRes.hitN = bounceDir;
                    giInitRes.radiance = skyMissRadNoWeight;
                    giInitRes.W = (skyLuma > 1e-6f) ? min(bounceWeight / skyCos, primIsRiggedSurface ? 10.0f : 256.0f) : 0.0f;
                    giInitRes.M = 1u;
                    giInitRes.freshThisFrame = true;
                    giInitRes.darkSteps = 0.0f;
                    giInitRes.kind = kRestirGiKindSky;
                    giInitRes.farHitT = bounceMaxDist;
                }
                else if (ptReplaceIndirect)
                {
                    const float3 skyMissRad = skyMissRadNoWeight * bounceWeight;
                    diffGiOut = float4(rrBypassDiffModulate ? (primaryAlbedo * skyMissRad) : skyMissRad, firedodoAlphaOfDarkSteps(0.0f));
                }
            }
        }
        if (!restirGiActive && rrBypassDiffModulate && diffGiOut.a > 0.0f)
        {
            diffGiOut = dxrApplyRrBypassRoomLight(diffGiOut, hitWorldPos, worldN, primaryAlbedo);
        }
    }

    // Paket 5 + Moving-Avatar Shadow Anti-Ghosting: FP16 RGBA uShadowOut carries
    // (shadowVis, signedShadowHitT, reflHitDist, reflValid); negative .g sign bit marks rigged-avatar casters.
    const float encodedShadowHitT = clamp(shadowHitT, 0.0f, 256.0f) * (shadowHitRigged ? -1.0f : 1.0f);
    uShadowOut[dtid.xy] = float4(
        shadowVis,
        encodedShadowHitT,
        reflHitDistValid ? clamp(reflHitDist, 0.0f, 65000.0f) : 0.0f,
        reflHitDistValid ? 1.0f : 0.0f);
    if (writeRrHitDist)
    {
        RWTexture2D<float> uRrHitDist = ResourceDescriptorHeap[uSrvHeapFrameBase + 8247u];
        float outHitDist = 0.0f;
        if (reflHitDistValid)
        {
            outHitDist = clamp(reflHitDist, 0.001f, 65000.0f);
        }
        else if (tracedReflRay)
        {
            outHitDist = clamp(maxShadowDist, 1.0f, 65000.0f);
        }
        uRrHitDist[dtid.xy] = outHitDist;
    }
    if (restirGiActive)
    {
        RWTexture2D<uint4> uRestirGiTemp = ResourceDescriptorHeap[uSrvHeapFrameBase + restirGiSlotBase + 3u];
        uRestirGiTemp[dtid.xy] = restirGiPackReservoir(giInitRes);
    }
    else if (splitDiffGiActive)
    {
        RWTexture2D<float4> uDiffGiOut = ResourceDescriptorHeap[uSrvHeapFrameBase + 8221u];
        uDiffGiOut[dtid.xy] = diffGiOut;
    }
    uReflOut[dtid.xy] = reflColor;
}

#ifdef FIREDODO_DXR_ENABLE_SER
[shader("raygeneration")]
void RGDxrBindlessSerMain()
{
    dxrTracePixelBody(DispatchRaysIndex().xy);
}
#else
[numthreads(8, 8, 1)]
void CSDxrBindlessTraceMain(uint3 dtid : SV_DispatchThreadID)
{
    dxrTracePixelBody(dtid.xy);
}
#endif
)") + std::string(R"(
#ifndef FIREDODO_DXR_ENABLE_SER
// Pre-lit zero-lag DXR sun shadow pass: traces ONLY the deterministic 0x02u sun shadow ray
// against current-frame opaque/alpha-cutout prepass depth + thin-GBuffer and writes (shadowVis,
// signedShadowHitT) into R16G16_FLOAT slot uShadowUavSlot (default 25339u).
[numthreads(8, 8, 1)]
void CSDxrSunShadowOnlyMain(uint3 dtid : SV_DispatchThreadID)
{
    const uint shadowSlot = (uShadowUavSlot != 0u) ? min(uShadowUavSlot, 32767u) : 25339u;
    const uint depthSlot  = (uDepthSrvSlot != 0u)  ? min(uDepthSrvSlot, 32767u)  : 8201u;
    const uint thinSlot   = (uThinGBufSrvSlot != 0u) ? min(uThinGBufSrvSlot, 32767u) : 8202u;

    RWTexture2D<float2> uSunShadowOut = ResourceDescriptorHeap[uSrvHeapFrameBase + shadowSlot];

    uint vpW = uViewportWidth;
    uint vpH = uViewportHeight;
    if (vpW == 0u || vpH == 0u)
    {
        uSunShadowOut.GetDimensions(vpW, vpH);
    }
    if (dtid.x >= vpW || dtid.y >= vpH || vpW == 0u || vpH == 0u)
    {
        return;
    }

    Texture2D<float>  tDepth    = ResourceDescriptorHeap[uSrvHeapFrameBase + depthSlot];
    Texture2D<float4> tThinGBuf = ResourceDescriptorHeap[uSrvHeapFrameBase + thinSlot];

    const float rawDepth = tDepth.Load(int3(dtid.xy, 0));
    const bool reverseZ = ((uDxrFlags.x & 1u) != 0u);
    const bool isSky = reverseZ ? (rawDepth <= 1e-6f) : (rawDepth >= 0.999999f);
    if (isSky)
    {
        uSunShadowOut[dtid.xy] = float2(1.0f, 0.0f);
        return;
    }

    const float4 thin = tThinGBuf.Load(int3(dtid.xy, 0));
    float3 worldN = decodeOctahedralNormal(thin.rg);

    const float2 uv = (float2(dtid.xy) + 0.5f) / float2(vpW, vpH);
    const float2 ndcXy = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    const float3 nearWorldPos = unprojectDxrPoint(ndcXy, reverseZ ? 1.0f : 0.0f);
    const float3 hitWorldPos  = unprojectDxrPoint(ndcXy, rawDepth);

    const float3 viewRayVec = hitWorldPos - nearWorldPos;
    const float viewDist = sqrt(max(dot(viewRayVec, viewRayVec), 1e-8f));
    const float3 incidentDir = viewRayVec / viewDist;
    {
        const float3 dxrViewDir = -incidentDir;
        float dxrNv = dot(worldN, dxrViewDir);
        if (dxrNv < -0.50f)
        {
            worldN = -worldN;
            dxrNv = -dxrNv;
        }
        if (dxrNv < 0.03f)
        {
            const float3 projN = worldN - dxrViewDir * (dxrNv - 0.03f);
            const float projLenSq = dot(projN, projN);
            worldN = (projLenSq > 1e-8f && isfinite(projLenSq)) ? (projN * rsqrt(projLenSq)) : dxrViewDir;
        }
    }
    const float ndotv = saturate(dot(worldN, -incidentDir));

    const bool hasPrimaryAlbedoGBuf = ((uDxrFlags.z & 2u) != 0u);
    uint pFlags8 = 0u;
    if (hasPrimaryAlbedoGBuf)
    {
        Texture2D<float4> tPrimaryAlbedo = ResourceDescriptorHeap[uSrvHeapFrameBase + 8238u];
        const float4 primGbuf = tPrimaryAlbedo.Load(int3(dtid.xy, 0));
        pFlags8 = uint(primGbuf.a * 255.0f + 0.5f);
    }
    const uint dxrAlphaCapPrimaryRaw = (uDxrFlags.x >> 8u) & 0xFFu;
    const uint maxShadowReflSteps = (dxrAlphaCapPrimaryRaw >= 6u) ? min(dxrAlphaCapPrimaryRaw, 64u) : 12u;

    float shadowVis = 1.0f;
    float shadowHitT = 0.0f;
    bool shadowHitRigged = false;
    dxrTraceSunShadowRay(
        hitWorldPos, worldN, viewDist, ndotv,
        hasPrimaryAlbedoGBuf, pFlags8, maxShadowReflSteps,
        shadowVis, shadowHitT, shadowHitRigged);

    const float encodedShadowHitT = clamp(shadowHitT, 0.0f, 256.0f) * (shadowHitRigged ? -1.0f : 1.0f);
    uSunShadowOut[dtid.xy] = float2(shadowVis, encodedShadowHitT);
}
#endif
)") + std::string(R"(
#ifndef FIREDODO_DXR_ENABLE_SER
// skin-light-copy-begin: firedodoGetSkinLightHlsl() in firedodo_d3d12_skin_look_hlsl_internal.h, word for word.
// 1 for flesh tones from pale to deep brown, 0 for white, grey and blue paint on the body.
float firedodoSkinWarmth(float3 linAlb)
{
    return saturate(4.0f * (linAlb.r - linAlb.b) / max(max(linAlb.r, linAlb.g), 1e-3f));
}

// How much light scatters inside the surface.
float firedodoSkinScatterWeight(uint skinClass, float3 linAlb, float roughness, float nonMetal)
{
    if (skinClass >= 2u)
    {
        return 0.0f;
    }
    if (skinClass == 1u)
    {
        return lerp(0.6f, 1.0f, firedodoSkinWarmth(linAlb)) * nonMetal;
    }
    // Not known: judge by colour (fair, tan and deep brown pass, cool blue cloth does not) and by gloss.
    const float notCoolBlueCloth = saturate(1.0f - saturate((linAlb.b - max(linAlb.r, linAlb.g) - 0.03f) / 0.08f));
    const float skinWarmBias = saturate((linAlb.r - linAlb.b + 0.04f) / 0.12f) * notCoolBlueCloth;
    return lerp(0.35f, 1.0f, skinWarmBias) * saturate((0.88f - roughness) / 0.22f) * nonMetal;
}

// Light that has travelled through skin: subtle per-channel softening across the shadow edge
// (red scatters slightly further than green and blue without turning shadows red or flat) and
// a warm translucent glow at thin rims lit from behind. Multiply by skin colour, light, shadow and weight.
float3 firedodoSkinScatterTerm(float3 N, float3 V, float3 L)
{
    const float NdotL = dot(N, L);
    const float lambert = max(0.0f, NdotL);
    const float wrapR = max(0.0f, max(0.0f, (NdotL + 0.22f) / 1.22f) - lambert);
    const float wrapG = max(0.0f, max(0.0f, (NdotL + 0.13f) / 1.13f) - lambert);
    const float wrapB = max(0.0f, max(0.0f, (NdotL + 0.07f) / 1.07f) - lambert);
    const float3 terminatorScatter = float3(wrapR, wrapG, wrapB) * 0.34f;
    const float rim = pow(1.0f - saturate(dot(N, V)), 2.2f);
    const float3 hTrans = normalize(L + N * 0.35f);
    const float backscatter = pow(saturate(dot(V, -hTrans)), 4.0f) * rim * 0.65f;
    const float backFacing = saturate((0.20f - NdotL) / 0.55f);
    return terminatorScatter + float3(1.0f, 0.52f, 0.32f) * (backscatter * backFacing * 0.42f);
}

// Light that has travelled through a leaf: green, and strongest when you look towards the light.
float3 firedodoLeafScatterTerm(float3 N, float3 V, float3 L)
{
    const float NdotL = dot(N, L);
    const float through = saturate(dot(V, -normalize(L + N * 0.25f)));
    const float wrap = max(0.0f, (0.30f - NdotL) / 1.30f);
    const float backFacing = saturate((0.30f - NdotL) / 0.60f);
    return float3(0.45f, 0.90f, 0.25f) * ((pow(through, 3.5f) * 0.595f + wrap * through * 0.20f) * backFacing * 0.65f);
}

// Bare skin has a thin film of oil even when its creator gave it no gloss map. The shine fades out
// where there is an authored gloss, and where rain has made the skin wet.
float firedodoSkinGlossWeight(float3 linAlb, float legacyGloss)
{
    return lerp(0.25f, 1.0f, firedodoSkinWarmth(linAlb)) * saturate(1.0f - legacyGloss / 0.15f);
}

// The highlight of that film: one tight lobe and one wide. extraVar is surface detail too small for
// the pixels; it widens both. The scale is that of old-style light, where white in full light is 1 and
// not 1 / pi. Multiply by light, shadow and weight.
float firedodoSkinGlossTerm(float3 N, float3 V, float3 L, float extraVar)
{
    const float NdotL = dot(N, L);
    if (NdotL <= 1e-4f)
    {
        return 0.0f;
    }
    const float NdotV = max(dot(N, V), 0.02f);
    const float3 H = normalize(L + V);
    const float NdotH = saturate(dot(N, H));
    const float grazing = 1.0f - saturate(dot(V, H));
    const float a2Tight = 0.0196f + extraVar;
    const float a2Wide = 0.1156f + extraVar;
    const float dTight = NdotH * NdotH * (a2Tight - 1.0f) + 1.0f;
    const float dWide = NdotH * NdotH * (a2Wide - 1.0f) + 1.0f;
    const float D = 0.45f * a2Tight / (dTight * dTight) + 0.55f * a2Wide / (dWide * dWide);
    const float a = sqrt(0.45f * a2Tight + 0.55f * a2Wide);
    const float Vis = 0.5f / max(NdotL * (NdotV * (1.0f - a) + a) + NdotV * (NdotL * (1.0f - a) + a), 1e-3f);
    const float g2 = grazing * grazing;
    const float F = 0.028f + 0.55f * (g2 * g2 * grazing);
    return min(F * D * Vis * NdotL, 4.0f);
}

// Curvature-modulated per-channel terminator wrap scatter (Eric Penner 2011): high-curvature features
// (nose bridge, nostrils, lips, ear rims, fingers) scatter red light wider than flat surfaces (forehead).
// curvature is in [0..1] (~0.42 is neutral, matching firedodoSkinScatterTerm's baseline wrap width).
float3 firedodoSkinTerminatorScatter(float3 N, float3 L, float curvature)
{
    const float NdotL = dot(N, L);
    const float lambert = max(0.0f, NdotL);
    const float curvScale = lerp(0.72f, 1.38f, saturate(curvature));
    const float wR = 0.22f * curvScale;
    const float wG = 0.13f * curvScale;
    const float wB = 0.07f * curvScale;
    const float wrapR = max(0.0f, max(0.0f, (NdotL + wR) / (1.0f + wR)) - lambert);
    const float wrapG = max(0.0f, max(0.0f, (NdotL + wG) / (1.0f + wG)) - lambert);
    const float wrapB = max(0.0f, max(0.0f, (NdotL + wB) / (1.0f + wB)) - lambert);
    return float3(wrapR, wrapG, wrapB) * 0.34f;
}

// Physical Beer-Lambert transmission through thin skin/cartilage (ears, nostrils, fingers) when backlit.
// thicknessM is physical distance in metres through the mesh; > 3.8 cm (skull/torso) fades cleanly to 0.
// Strictly forward-scattered so front-viewed shadows never bleach or lift.
float3 firedodoSkinTransmissionTerm(float3 N, float3 V, float3 L, float thicknessM)
{
    if (thicknessM <= 0.0f || thicknessM >= 0.042f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float backWrap = saturate((-dot(N, L) + 0.08f) / 0.65f);
    if (backWrap <= 1e-4f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float s = clamp(thicknessM, 0.0035f, 0.042f);
    const float fadeOut = smoothstep(0.040f, 0.016f, s);
    // Extinction sigma_t (1/m): red penetrates ~12 mm through haemoglobin, green/blue absorb rapidly.
    const float tR = exp2(-1.44269504f * s * 85.0f);
    const float tG = exp2(-1.44269504f * s * 240.0f);
    const float tB = exp2(-1.44269504f * s * 420.0f);
    const float3 hRaw = L + N * 0.35f;
    const float hLenSq = dot(hRaw, hRaw);
    const float3 hTrans = (hLenSq > 1e-6f) ? (hRaw * rsqrt(hLenSq)) : L;
    const float rimGraz = pow(1.0f - saturate(dot(N, V)), 3.0f);
    const float fwd = pow(saturate(dot(V, -hTrans)), 3.0f) + rimGraz * 0.04f;
    const float gain = fwd * backWrap * fadeOut * 1.05f;
    return min(float3(tR, tG, tB) * gain, float3(1.4f, 0.85f, 0.55f));
}

// Peach fuzz / microscopic vellus hair shimmer (Charlie Sheen BRDF, Estevez & Kulla 2017, plus grazing
// backlit contour scatter). Zero washout head-on; warm-tinted so deep brown skin never turns ashy grey.
float3 firedodoSkinSheenTint(float3 linAlb)
{
    const float r = max(linAlb.r, 0.004f);
    const float g = max(linAlb.g, 0.004f);
    const float b = max(linAlb.b, 0.004f);
    const float albLuma = 0.2126f * r + 0.7152f * g + 0.0722f * b;
    const float darkGuard = lerp(0.40f, 1.0f, smoothstep(0.015f, 0.22f, albLuma));
    const float sr = saturate(sqrt(r) * 1.08f);
    const float sg = saturate(sqrt(g) * 1.08f);
    const float sb = saturate(sqrt(b) * 1.08f);
    return float3(
        lerp(0.92f, sr, 0.65f),
        lerp(0.80f, sg, 0.65f),
        lerp(0.70f, sb, 0.65f)) * darkGuard;
}

float3 firedodoSkinSheenTerm(float3 N, float3 V, float3 L, float3 linAlb)
{
    const float NdotV = max(dot(N, V), 0.02f);
    const float grazing = pow(1.0f - NdotV, 2.2f);
    if (grazing <= 1e-4f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float NdotL = dot(N, L);
    const float wrapNdl = saturate((NdotL + 0.15f) / 1.15f);
    float charlie = 0.0f;
    const float3 hSum = L + V;
    const float hLenSq = dot(hSum, hSum);
    if (hLenSq > 1e-5f && wrapNdl > 1e-4f)
    {
        const float3 H = hSum * rsqrt(hLenSq);
        const float NdotH = saturate(dot(N, H));
        const float sin2H = max(1.0f - NdotH * NdotH, 1e-4f);
        const float invR = 1.65f; // alpha ~= 0.606 soft vellus fuzz
        const float D = (2.0f + invR) * pow(sin2H, 0.5f * invR) * (1.0f / 6.2831853f);
        const float nlVis = max(NdotL, 0.08f);
        const float Vis = 0.25f / max(nlVis + NdotV - nlVis * NdotV, 0.05f);
        charlie = D * Vis * wrapNdl;
    }
    const float backDot = saturate(dot(V, -L));
    const float backFuzz = pow(backDot, 3.0f) * smoothstep(-0.20f, 0.35f, NdotL) * 0.65f;
    const float energy = min((charlie * 0.85f + backFuzz * 1.05f) * grazing, 0.85f);
    return firedodoSkinSheenTint(linAlb) * energy;
}

// Grazing peach-fuzz contour rim for ambient IBL (shadow-damped at call site so deep shadows stay clean).
float3 firedodoSkinEnvSheen(float NdotV, float3 linAlb)
{
    const float grazing = pow(1.0f - saturate(NdotV), 3.6f);
    return firedodoSkinSheenTint(linAlb) * (grazing * 0.055f);
}

// Secondary dual-lobe oil complement for skin that already has an authored gloss map (Blinn heads) or
// PBR roughness (PBR bodies). Fades out below 0.08 (bare-skin gloss owns that) and above 0.75 (wet/latex).
float firedodoSkinAuthoredDualLobeWeight(float3 linAlb, float authoredGloss)
{
    const float band = smoothstep(0.08f, 0.20f, authoredGloss) * (1.0f - smoothstep(0.58f, 0.76f, authoredGloss));
    return lerp(0.25f, 1.0f, firedodoSkinWarmth(linAlb)) * band * 0.42f;
}

// Dual-normal for skin: diffuse + subsurface light scatters 1-3 mm beneath the epidermis (soft normal),
// while specular reflects off crisp surface pores (full mapped normal).
float3 firedodoSkinDiffuseNormal(float3 geomN, float3 mappedN, float softness)
{
    const float t = saturate(softness);
    const float3 mixed = mappedN * (1.0f - t) + geomN * t;
    const float lenSq = dot(mixed, mixed);
    return (lenSq > 1e-8f) ? (mixed * rsqrt(lenSq)) : geomN;
}

// Wet cornea / tear-film specular highlight on smooth geometric normal (IOR 1.376 -> F0 = 0.025).
// Tight clearcoat GGX lobe (alpha = 0.038, a^2 = 0.00145) with extraVar Specular AA so catchlights
// stay jewel-sharp in portraits and never sparkle from afar. Same light scale as firedodoSkinGlossTerm.
float firedodoEyeGlossTerm(float3 N, float3 V, float3 L, float extraVar)
{
    const float NdotL = dot(N, L);
    if (NdotL <= 1e-4f)
    {
        return 0.0f;
    }
    const float NdotV = max(dot(N, V), 0.02f);
    const float3 H = normalize(L + V);
    const float NdotH = saturate(dot(N, H));
    const float grazing = 1.0f - saturate(dot(V, H));
    const float a2 = 0.00145f + extraVar;
    const float d = NdotH * NdotH * (a2 - 1.0f) + 1.0f;
    const float D = a2 / max(d * d, 1e-6f);
    const float a = sqrt(a2);
    const float Vis = 0.5f / max(NdotL * (NdotV * (1.0f - a) + a) + NdotV * (NdotL * (1.0f - a) + a), 1e-3f);
    const float g2 = grazing * grazing;
    const float F = 0.025f + 0.975f * (g2 * g2 * grazing);
    return min(F * D * Vis * NdotL, 8.0f);
}
// skin-light-copy-end
)") + std::string(R"(
// ============================================================================
// Wildfire R154 (Path Tracing Steg 2): Spatiotemporal ReSTIR DI (Bitterli et al. 2020)
// Exact SL point light / spotlight / projector cookie BRDF + hardware DXR shadow rays
// ============================================================================
uint restirPackOct8x8(float3 n)
{
    const float invL1 = rcp(max(abs(n.x) + abs(n.y) + abs(n.z), 1e-8f));
    n *= invL1;
    if (n.z < 0.0f)
    {
        const float2 sgn = float2(n.x >= 0.0f ? 1.0f : -1.0f, n.y >= 0.0f ? 1.0f : -1.0f);
        n.xy = (1.0f - abs(n.yx)) * sgn;
    }
    const uint ox = min(uint(saturate(n.x * 0.5f + 0.5f) * 255.0f + 0.5f), 255u);
    const uint oy = min(uint(saturate(n.y * 0.5f + 0.5f) * 255.0f + 0.5f), 255u);
    return ox | (oy << 8u);
}

float3 restirUnpackOct8x8(uint packed)
{
    const float2 enc = float2(float(packed & 255u), float((packed >> 8u) & 255u)) * (1.0f / 255.0f);
    return decodeOctahedralNormal(enc);
}

uint restirPackGeoHint(float viewDist, float3 worldN)
{
    const uint distF16 = f32tof16(clamp(viewDist, 0.0f, 65000.0f)) & 0xFFFFu;
    return distF16 | (restirPackOct8x8(worldN) << 16u);
}

void restirUnpackGeoHint(uint geoHint, out float outViewDist, out float3 outWorldN)
{
    outViewDist = f16tof32(geoHint & 0xFFFFu);
    outWorldN = restirUnpackOct8x8(geoHint >> 16u);
}

uint restirNextRand(inout uint state)
{
    state = state * 747796405u + 2891336453u;
    const uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float restirRand01(inout uint state)
{
    return float(restirNextRand(state) & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

// The prepass marks old-style rigged surfaces that are not cut-outs in the top two bits: 1 = skin, 2 = not known,
// and marks verified rigged PBR skin (non-cutout, non-metallic, roughness > 0.18) with bit 4 (16u).
// Returns how strongly light scatters in the surface (x) and shines on it (y).
// A leaf has a negative x: how much of the light from behind comes through.
float2 restirSkinWeights(uint flags8, float3 albedo, float roughness)
{
    if ((flags8 & 12u) == 8u)
    {
        return float2(((flags8 & 2u) == 0u) ? -1.0f : ((uDxrSkinLook.z > 0.0f) ? -0.2f : 0.0f), 0.0f);
    }
    const uint mark = (flags8 >> 6u) & 3u;
    if ((flags8 & 30u) == 22u && mark == 0u && roughness > 0.18f)
    {
        return float2(
            uDxrSkinLook.x * firedodoSkinScatterWeight(1u, albedo, roughness, 1.0f),
            uDxrSkinLook.y * firedodoSkinAuthoredDualLobeWeight(albedo, 1.0f - roughness));
    }
    if ((flags8 & 14u) != 4u || (mark != 1u && mark != 2u))
    {
        return float2(0.0f, 0.0f);
    }
    const float authoredGloss = 1.0f - roughness;
    const float glossW = (mark == 1u)
        ? (uDxrSkinLook.y * (firedodoSkinGlossWeight(albedo, authoredGloss) + firedodoSkinAuthoredDualLobeWeight(albedo, authoredGloss)))
        : 0.0f;
    return float2(
        uDxrSkinLook.x * firedodoSkinScatterWeight((mark == 1u) ? 1u : 0u, albedo, 0.5f, 1.0f),
        glossW);
}

// Scattered lamp light, at the strength the raster lamps have. It ends where the shadow ray would start
// inside the body.
float3 restirSkinScatter(float3 N, float3 V, float3 L, float NdotL, float strength)
{
    return firedodoSkinScatterTerm(N, V, L) * (0.70f * strength * saturate((NdotL + 0.35f) * 5.0f));
}

// Phase 2: Hardware DXR physical skin thickness probe (ears, nostrils, fingers).
)") + std::string(R"(
// Casts a short exit ray into back-facing triangles along lightDir to measure tissue thickness in metres
// (<= 4.2 cm), then checks visibility from the exit point to the lamp so walls/hair never leak light.
float traceDxrSkinThickness(
    float3 hitWorldPos,
    float3 worldN,
    float3 lightDir,
    float lightDist,
    float emitterClearance,
    out float outBackVis)
{
    outBackVis = 0.0f;
    if (dot(worldN, lightDir) >= 0.25f || lightDist <= 0.05f)
    {
        return 0.0f;
    }
    RayDesc exitRay;
    exitRay.Origin = hitWorldPos + lightDir * 0.003f - worldN * 0.001f;
    exitRay.Direction = lightDir;
    exitRay.TMin = 0.001f;
    exitRay.TMax = min(0.039f, max(lightDist - 0.02f, 0.002f));
    FIREDODO_RAYQUERY rqExit;
    rqExit.TraceRayInline(
        gSceneTlas,
        RAY_FLAG_CULL_FRONT_FACING_TRIANGLES | RAY_FLAG_CULL_NON_OPAQUE,
        0x04u,
        exitRay);
    while (rqExit.Proceed()) {}
    if (rqExit.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
    {
        return 0.0f;
    }
    const float thickM = rqExit.CommittedRayT() + 0.003f;
    if (thickM <= 0.002f || thickM >= 0.042f)
    {
        return 0.0f;
    }
    const float3 exitPos = hitWorldPos + lightDir * (thickM + 0.006f);
    const float remDist = max(lightDist - (thickM + 0.006f), 0.01f);
    outBackVis = traceDxrPunctualShadowVis(exitPos, lightDir, remDist, emitterClearance, 8u);
    return (outBackVis > 0.01f) ? thickM : 0.0f;
}

// Evaluates incident radiance from a local light specifically for back-lit thin-skin transmission.
float3 evalRestirBacklitSkinLightRad(
    uint li,
    float3 posCamRel,
    out float3 outL,
    out float outDist,
    out float outClearance)
{
    outL = float3(0.0f, 0.0f, 1.0f);
    outDist = 0.0f;
    outClearance = 0.0f;
    StructuredBuffer<DxrGpuPunctualLight> gLights = ResourceDescriptorHeap[uSrvHeapFrameBase + 8212u];
    const DxrGpuPunctualLight lt = gLights[li];
    const float radius = lt.posCamRelAndRadius.w;
    if (radius <= 1e-4f) { return float3(0.0f, 0.0f, 0.0f); }
    const float3 toLight = lt.posCamRelAndRadius.xyz - posCamRel;
    const float distSq = dot(toLight, toLight);
    if (distSq >= radius * radius) { return float3(0.0f, 0.0f, 0.0f); }
    const float invDist = rsqrt(max(distSq, 1e-6f));
    outDist = distSq * invDist;
    outL = toLight * invDist;
    const float dNorm = saturate(outDist * rcp(max(radius, 1e-4f)));
    const float d2 = dNorm * dNorm;
    const float edgeWin = saturate(1.0f - d2 * d2);
    const float falloffExp = clamp(lt.colorLinearAndFalloff.w, 0.0f, 4.0f);
    const float baseAtten = 1.0f - saturate((dNorm + falloffExp) * rcp(1.0f + falloffExp));
    const float distAtten = (baseAtten * baseAtten) * (edgeWin * edgeWin) * 2.0f;
    if (distAtten <= 1e-5f) { return float3(0.0f, 0.0f, 0.0f); }
    outClearance = restirComputeEmitterClearance(lt, outL, outDist);
    float coneAtten = 1.0f;
    float3 cookieRgb = float3(1.0f, 1.0f, 1.0f);
    const uint projCode = uint(max(lt.projParams.w, 0.0f) + 0.5f);
    if ((projCode & 1u) != 0u)
    {
        const float3 spotDirN = normalize(lt.spotDirAndCosCutoff.xyz);
        const float4 projClip = mul(lt.worldCamRelToProjUvClip, float4(posCamRel, 1.0f));
        if (projClip.w <= 1e-5f || dot(-outL, spotDirN) <= 0.0f) { return float3(0.0f, 0.0f, 0.0f); }
        const float2 projUv = projClip.xy * rcp(projClip.w);
        if (projUv.x <= 0.0f || projUv.x >= 1.0f || projUv.y <= 0.0f || projUv.y >= 1.0f) { return float3(0.0f, 0.0f, 0.0f); }
        const float2 border2 = min(projUv, 1.0f - projUv);
        coneAtten = smoothstep(0.0f, 0.025f, min(border2.x, border2.y));
        const uint cookieSlot = uint(max(lt.projParams.x, 0.0f) + 0.5f);
        if (cookieSlot > 0u)
        {
            const uint dxrSamplerBankBase = min(uSrvHeapFrameBase >> 15u, 2u) * 16u;
            SamplerState sClampUnbiased = SamplerDescriptorHeap[dxrSamplerBankBase + 8u];
            Texture2D<float4> cookieTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(cookieSlot, 32767u))];
            const float focusMip = saturate((outDist - lt.projParams.z) / max(radius, 0.1f)) * 5.0f;
            const float4 cookieS = cookieTex.SampleLevel(sClampUnbiased, projUv, focusMip);
            cookieRgb = dxrSrgbToLinearRgb(saturate(cookieS.rgb)) * cookieS.a;
        }
    }
    else if (lt.spotDirAndCosCutoff.w > -0.99f)
    {
        const float cosTheta = dot(-outL, normalize(lt.spotDirAndCosCutoff.xyz));
        if (cosTheta <= lt.spotDirAndCosCutoff.w) { return float3(0.0f, 0.0f, 0.0f); }
        const float softSpan = max(0.025f, (1.0f - lt.spotDirAndCosCutoff.w) * 0.28f);
        coneAtten = smoothstep(lt.spotDirAndCosCutoff.w, min(1.0f, lt.spotDirAndCosCutoff.w + softSpan), cosTheta);
    }
    return max(lt.colorLinearAndFalloff.rgb, 0.0f) * (distAtten * coneAtten) * cookieRgb;
}

// The side of the surface that the lamp is on. Only a leaf can be lit on its far side.
float3 restirLitSide(float3 N, float3 L, float skinScatter)
{
    return (skinScatter < 0.0f && dot(N, L) < 0.0f) ? -N : N;
}
)") + std::string(R"(
// Exact glTF PBR GGX + SL Legacy Blinn-Phong punctual light evaluation (matches PSLitMain 1:1).
float3 evalRestirLightContribution(
    uint li,
    float3 posCamRel,
    float3 N,
    float3 V,
    float3 baseAlbedo,
    float roughness,
    float metallic,
    bool isPbr,
    float3 skin, // x = scattering (negative on a leaf), y = shine, z = surface detail too small for the pixels
    out float3 outL,
    out float outDist,
    out float outClearance,
    out float outTargetPdf)
{
    outL = float3(0.0f, 0.0f, 1.0f);
    outDist = 0.0f;
    outClearance = 0.0f;
    outTargetPdf = 0.0f;

    StructuredBuffer<DxrGpuPunctualLight> gLights = ResourceDescriptorHeap[uSrvHeapFrameBase + 8212u];
    const DxrGpuPunctualLight lt = gLights[li];
    const float radius = lt.posCamRelAndRadius.w;
    if (radius <= 1e-4f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float3 toLight = lt.posCamRelAndRadius.xyz - posCamRel;
    const float distSq = dot(toLight, toLight);
    const float radSq = radius * radius;
    if (distSq >= radSq)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float unnormNdotL = dot(N, toLight);
    const uint projCode = uint(max(lt.projParams.w, 0.0f) + 0.5f);
    const bool isProjector = ((projCode & 1u) != 0u);
    const float projAmbiance = isProjector ? saturate(lt.projParams.y) : 0.0f;
    // Light scatters some way past the edge of the lit side of skin.
    const bool reachesSkin = (skin.x > 0.0f) && (unnormNdotL * unnormNdotL < 0.1225f * distSq);
    const bool isLeaf = (skin.x < 0.0f);
    if (unnormNdotL <= 0.0f && projAmbiance <= 1e-4f && !reachesSkin && !isLeaf)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }

    const float invDist = rsqrt(max(distSq, 1e-6f));
    outDist = distSq * invDist;
    const float dNorm = saturate(outDist * rcp(max(radius, 1e-4f)));
    const float d2 = dNorm * dNorm;
    const float edgeWin = saturate(1.0f - d2 * d2);
    const float falloffExp = clamp(lt.colorLinearAndFalloff.w, 0.0f, 4.0f);
    const float baseAtten = 1.0f - saturate((dNorm + falloffExp) * rcp(1.0f + falloffExp));
    const float distAtten = (baseAtten * baseAtten) * (edgeWin * edgeWin) * 2.0f;
    if (distAtten <= 1e-5f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }

    outL = toLight * invDist;
    outClearance = restirComputeEmitterClearance(lt, outL, outDist);

    float3 cookieRgb = float3(1.0f, 1.0f, 1.0f);
    float coneAtten = 1.0f;
    if (isProjector)
    {
        const float3 spotDirN = normalize(lt.spotDirAndCosCutoff.xyz);
        const float4 projClip = mul(lt.worldCamRelToProjUvClip, float4(posCamRel, 1.0f));
        if (projClip.w <= 1e-5f || dot(-outL, spotDirN) <= 0.0f)
        {
            return float3(0.0f, 0.0f, 0.0f);
        }
        const float2 projUv = projClip.xy * rcp(projClip.w);
        if (projUv.x <= 0.0f || projUv.x >= 1.0f || projUv.y <= 0.0f || projUv.y >= 1.0f)
        {
            return float3(0.0f, 0.0f, 0.0f);
        }
        const float2 border2 = min(projUv, 1.0f - projUv);
        coneAtten = smoothstep(0.0f, 0.025f, min(border2.x, border2.y));
        const uint cookieSlot = uint(max(lt.projParams.x, 0.0f) + 0.5f);
        if (cookieSlot > 0u)
        {
            const uint dxrSamplerBankBase = min(uSrvHeapFrameBase >> 15u, 2u) * 16u;
            SamplerState sClampUnbiased = SamplerDescriptorHeap[dxrSamplerBankBase + 8u];
            Texture2D<float4> cookieTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(cookieSlot, 32767u))];
            const float focusMip = saturate((outDist - lt.projParams.z) / max(radius, 0.1f)) * 5.0f;
            const float4 cookieS = cookieTex.SampleLevel(sClampUnbiased, projUv, focusMip);
            cookieRgb = dxrSrgbToLinearRgb(saturate(cookieS.rgb)) * cookieS.a;
        }
        else if (lt.spotDirAndCosCutoff.w > -0.99f)
        {
            const float cosTheta = dot(-outL, spotDirN);
            if (cosTheta <= lt.spotDirAndCosCutoff.w)
            {
                return float3(0.0f, 0.0f, 0.0f);
            }
            const float softSpan = max(0.02f, (1.0f - lt.spotDirAndCosCutoff.w) * clamp(0.35f - lt.projParams.z * 0.05f, 0.06f, 0.45f));
            coneAtten *= smoothstep(lt.spotDirAndCosCutoff.w, min(1.0f, lt.spotDirAndCosCutoff.w + softSpan), cosTheta);
        }
    }
    else if (lt.spotDirAndCosCutoff.w > -0.99f)
    {
        const float cosTheta = dot(-outL, normalize(lt.spotDirAndCosCutoff.xyz));
        if (cosTheta <= lt.spotDirAndCosCutoff.w)
        {
            return float3(0.0f, 0.0f, 0.0f);
        }
        const float softSpan = max(0.025f, (1.0f - lt.spotDirAndCosCutoff.w) * 0.28f);
        coneAtten = smoothstep(lt.spotDirAndCosCutoff.w, min(1.0f, lt.spotDirAndCosCutoff.w + softSpan), cosTheta);
    }

    const float3 baseRad = max(lt.colorLinearAndFalloff.rgb, 0.0f) * (distAtten * coneAtten) * cookieRgb;
    if (dot(baseRad, float3(1.0f, 1.0f, 1.0f)) <= 1e-6f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }

    float NdotL = saturate(unnormNdotL * invDist);
    float3 totalLit = float3(0.0f, 0.0f, 0.0f);
    if (isLeaf)
    {
        totalLit = baseAlbedo * firedodoLeafScatterTerm(N, V, outL) * baseRad *
            (0.70f * uDxrSkinLook.z * saturate(1.0f - metallic * 4.0f));
        if (!isPbr && unnormNdotL < 0.0f)
        {
            N = -N;
            NdotL = lerp(0.30f, 1.0f, -unnormNdotL * invDist);
        }
    }
    if (isPbr)
    {
        const float3 dc = baseAlbedo * 0.96f * (1.0f - metallic);
        const float3 sc = lerp(float3(0.04f, 0.04f, 0.04f), baseAlbedo, metallic);
        if (NdotL > 1e-4f)
        {
            const float NdotV = max(dot(N, V), 1e-4f);
            const float3 H = normalize(outL + V);
            const float NdotH = saturate(dot(N, H));
            const float VdotH = saturate(dot(V, H));
            const float a = max(roughness * roughness, 0.002f);
            const float a2 = a * a;
            const float dDenom = NdotH * NdotH * (a2 - 1.0f) + 1.0f;
            const float D = a2 / max(3.14159265f * dDenom * dDenom, 1e-6f);
            const float visV = NdotL * sqrt(NdotV * NdotV * (1.0f - a2) + a2);
            const float visL = NdotV * sqrt(NdotL * NdotL * (1.0f - a2) + a2);
            const float Vis = 0.5f / max(visV + visL, 1e-5f);
            const float3 F = sc + (1.0f - sc) * pow(1.0f - VdotH, 5.0f);
            const float3 diffP = dc * (1.0f / 3.14159265f) * (1.0f - F);
            const float3 specP = F * (D * Vis);
            totalLit += clamp(NdotL * (diffP + specP), 0.0f, 12.0f) * baseRad * 3.0f;
        }
        if (projAmbiance > 1e-4f)
        {
            totalLit += dc * baseRad * (projAmbiance * 0.55f);
        }
        if (skin.x > 0.0f)
        {
            totalLit += baseAlbedo * restirSkinScatter(N, V, outL, unnormNdotL * invDist, skin.x) * baseRad;
        }
    }
    else
    {
        if (NdotL > 1e-4f)
        {
            const float3 diffTerm = baseAlbedo * NdotL;
            float3 specTerm = float3(0.0f, 0.0f, 0.0f);
            const bool isEyeClearcoat = (skin.x == 0.0f && skin.y == 0.0f && skin.z > 0.0f);
            const float bpGloss = saturate(1.0f - roughness);
            if (bpGloss > 1e-4f && !isEyeClearcoat)
            {
                const float bpSpecPow = exp2(7.5f * bpGloss + 1.0f);
                const float3 H = normalize(outL + V);
                const float NdotH = saturate(dot(N, H));
                if (NdotH > 1e-4f)
                {
                    // Conservative legacy specular tint approximation (matching dark SL specular maps without G-buffer specTint)
                    const float3 legSpecTint = lerp(float3(0.22f, 0.22f, 0.22f), saturate(baseAlbedo * 0.65f + 0.14f), 0.5f);
                    specTerm = min(legSpecTint * ((bpSpecPow + 2.0f) * 0.028f * bpGloss) * pow(NdotH, bpSpecPow) * NdotL, float3(3.0f, 3.0f, 3.0f));
                }
            }
            totalLit += (diffTerm + specTerm) * baseRad;
        }
        if (projAmbiance > 1e-4f)
        {
            totalLit += baseAlbedo * baseRad * (projAmbiance * 0.55f);
        }
        if (skin.x > 0.0f)
        {
            totalLit += baseAlbedo * restirSkinScatter(N, V, outL, unnormNdotL * invDist, skin.x) * baseRad;
        }
    }
    outTargetPdf = dot(max(totalLit, 0.0f), float3(0.2126f, 0.7152f, 0.0722f));
    // The shine and peach-fuzz sheen do not steer the choice of lamp, so the choice stays steady when the camera moves.
    if (skin.y > 0.0f)
    {
        totalLit += baseRad * (skin.y * firedodoSkinGlossTerm(N, V, outL, skin.z));
    }
    else if (skin.x == 0.0f && skin.z > 0.0f)
    {
        totalLit += baseRad * (firedodoEyeGlossTerm(N, V, outL, skin.z) * 1.4f);
    }
    const float dxrSheenStr = dxrSkinSheenStrength();
    if (skin.x > 0.0f && dxrSheenStr > 1e-3f)
    {
        totalLit += baseRad * firedodoSkinSheenTerm(N, V, outL, baseAlbedo) * (dxrSheenStr * saturate(skin.x) * 0.55f);
    }
    // Phase 4C: Compact Marschner/Kajiya-Kay hair highlight on hashed/cutout rigged hair cards in ReSTIR DI.
    if (skin.z < -1e-3f)
    {
        const float hairStr = -skin.z;
        const float3 fallbackAxis = (abs(N.z) < 0.92f) ? float3(0.0f, 0.0f, -1.0f) : float3(1.0f, 0.0f, 0.0f);
        const float3 rawT = fallbackAxis - N * dot(fallbackAxis, N);
        const float tLenSq = dot(rawT, rawT);
        const float3 T = (tLenSq > 1e-6f) ? (rawT * rsqrt(tLenSq)) : float3(0.0f, 0.0f, -1.0f);
        const float3 hSum = outL + V;
        const float hLenSq = dot(hSum, hSum);
        if (hLenSq > 1e-6f)
        {
            const float3 H = hSum * rsqrt(hLenSq);
            const float tiltSign = clamp(dot(T, float3(0.0f, 0.0f, -1.0f)) * 3.5f, -1.0f, 1.0f);
            const float3 T1 = normalize(T - N * (0.055f * tiltSign));
            const float3 T2 = normalize(T + N * (0.110f * tiltSign));
            const float sin1 = sqrt(max(0.0f, 1.0f - dot(T1, H) * dot(T1, H)));
            const float sin2 = sqrt(max(0.0f, 1.0f - dot(T2, H) * dot(T2, H)));
            const float hairRoughR = isPbr ? roughness : clamp(0.40f - saturate(1.0f - roughness) * 0.16f, 0.24f, 0.40f);
            const float rEff = clamp(hairRoughR, 0.20f, 0.65f);
            const float rt = (rEff - 0.20f) * (1.0f / 0.45f);
            const float albLuma = dot(max(baseAlbedo, 0.0f), float3(0.2126f, 0.7152f, 0.0722f));
            const float depthR = lerp(0.16f, 1.0f, pow(smoothstep(0.003f, 0.10f, albLuma), 0.65f));
            const float depthG = lerp(0.10f, 1.0f, pow(smoothstep(0.003f, 0.16f, albLuma), 0.75f));
            const float3 hairTint = lerp(float3(0.24f, 0.25f, 0.28f), saturate(pow(max(baseAlbedo, 0.004f), 0.75f) * 1.12f), 0.88f);
            const float specH = smoothstep(0.02f, 0.40f, dot(N, outL));
            const float nvH = saturate(abs(dot(N, V)));
            const float fresH = 0.046f + 0.954f * pow(1.0f - nvH, 5.0f);
            const float3 lobeR = float3(1.0f, 1.0f, 1.0f) * (pow(sin1, lerp(145.0f, 64.0f, rt)) * (0.20f + 0.30f * fresH) * depthR);
            const float3 lobeTRT = hairTint * (pow(sin2, lerp(48.0f, 22.0f, rt)) * 0.26f * depthG);
            const float blinnBalR = isPbr ? 0.68f : lerp(0.72f, 0.48f, saturate(1.0f - roughness));
            totalLit += clamp((lobeR + lobeTRT) * specH * (hairStr * blinnBalR), 0.0f, 3.0f) * baseRad;
            // Include a view-independent conservative floor in outTargetPdf so grazing lights cannot
            // receive huge ReSTIR finalW multipliers that amplify hair specular into bright sparklies.
            const float hairPdfFloor = dot(max(baseRad, 0.0f), float3(0.2126f, 0.7152f, 0.0722f)) * saturate(specH * hairStr * 0.22f);
            outTargetPdf = max(outTargetPdf, hairPdfFloor);
        }
    }
    return max(totalLit, 0.0f);
}
)") + std::string(R"(
bool restirLoadPrimarySurface(
    uint2 px,
    uint vpW,
    uint vpH,
    uint depthSlot,
    uint thinSlot,
    out float3 outHitWorldPos,
    out float3 outHitCamRel,
    out float3 outWorldN,
    out float3 outViewDir,
    out float outViewDist,
    out float outViewZ,
    out float3 outAlbedo,
    out float outRoughness,
    out float outMetallic,
    out bool outIsPbr,
    out bool outIsRigged,
    out bool outIsLegacyGuess,
    out float3 outSkin)
{
    outHitWorldPos = float3(0.0f, 0.0f, 0.0f);
    outHitCamRel = float3(0.0f, 0.0f, 0.0f);
    outWorldN = float3(0.0f, 0.0f, 1.0f);
    outViewDir = float3(0.0f, 0.0f, 1.0f);
    outViewDist = 0.0f;
    outViewZ = 0.0f;
    outAlbedo = float3(0.18f, 0.18f, 0.18f);
    outRoughness = 0.5f;
    outMetallic = 0.0f;
    outIsPbr = false;
    outIsRigged = false;
    outIsLegacyGuess = false;
    outSkin = float3(0.0f, 0.0f, 0.0f);

    Texture2D<float>  tDepth    = ResourceDescriptorHeap[uSrvHeapFrameBase + depthSlot];
    Texture2D<float4> tThinGBuf = ResourceDescriptorHeap[uSrvHeapFrameBase + thinSlot];
    const float rawDepth = tDepth.Load(int3(px, 0));
    const bool reverseZ = ((uDxrFlags.x & 1u) != 0u);
    const bool isSky = reverseZ ? (rawDepth <= 1e-6f) : (rawDepth >= 0.999999f);
    if (isSky)
    {
        return false;
    }

    const float4 thin = tThinGBuf.Load(int3(px, 0));
    float3 worldN = decodeOctahedralNormal(thin.rg);
    const float roughness = saturate(thin.b);

    const float2 uv = (float2(px) + 0.5f) / float2(vpW, vpH);
    const float2 ndcXy = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    const float3 nearWorldPos = unprojectDxrPoint(ndcXy, reverseZ ? 1.0f : 0.0f);
    const float4 hitClipH = mul(uDxrInvViewProj, float4(ndcXy, rawDepth, 1.0f));
    const float hitInvW = (abs(hitClipH.w) > 1e-7f) ? (1.0f / hitClipH.w) : 1.0f;
    float3 hitWorldPos = hitClipH.xyz * hitInvW;
    if ((uDxrFlags.y & 1u) != 0u)
    {
        hitWorldPos += uDxrCameraOriginAndRoughCut.xyz;
    }
    const float3 viewRayVec = hitWorldPos - nearWorldPos;
    const float viewDist = sqrt(max(dot(viewRayVec, viewRayVec), 1e-8f));
    const float exactViewZ = (abs(hitClipH.w) > 1e-7f) ? max(hitInvW, 0.0f) : viewDist;
    const float3 incidentDir = viewRayVec / viewDist;
    {
        const float3 restirViewDir = -incidentDir;
        float restirNv = dot(worldN, restirViewDir);
        if (restirNv < -0.50f)
        {
            worldN = -worldN;
            restirNv = -restirNv;
        }
        if (restirNv < 0.03f)
        {
            const float3 projN = worldN - restirViewDir * (restirNv - 0.03f);
            const float projLenSq = dot(projN, projN);
            worldN = (projLenSq > 1e-8f && isfinite(projLenSq)) ? (projN * rsqrt(projLenSq)) : restirViewDir;
        }
    }

    outHitWorldPos = hitWorldPos;
    outHitCamRel = hitWorldPos - uDxrCameraOriginAndRoughCut.xyz;
    outWorldN = worldN;
    outViewDir = -incidentDir;
    outViewDist = viewDist;
    outViewZ = exactViewZ;
    outRoughness = roughness;

    if ((uDxrFlags.z & 2u) != 0u)
    {
        Texture2D<float4> tPrimaryAlbedo = ResourceDescriptorHeap[uSrvHeapFrameBase + 8238u];
        const float4 primGbuf = tPrimaryAlbedo.Load(int3(px, 0));
        const uint pFlags8 = uint(primGbuf.a * 255.0f + 0.5f);
        if ((pFlags8 & 1u) != 0u)
        {
            // Wildfire R154b: Pure fullbright/unlit surfaces (!isPbr && hasEmissive && metal2Bit==3)
            // receive zero punctual lights in PSLitMain; skip them here to prevent neon/lamp overexposure.
            const bool isUnlitFullbright = ((pFlags8 & 34u) == 32u) && (((pFlags8 >> 6u) & 3u) == 3u);
            if (isUnlitFullbright)
            {
                return false;
            }
            outAlbedo = dxrSrgbToLinearRgb(primGbuf.rgb);
            outIsPbr = (pFlags8 & 2u) != 0u;
            outIsRigged = (pFlags8 & 4u) != 0u;
            outIsLegacyGuess = !outIsPbr && (((pFlags8 >> 6u) & 3u) == 2u);
            const float gbufMetal = float((pFlags8 >> 6u) & 3u) * (1.0f / 3.0f);
            outMetallic = outIsPbr ? gbufMetal : 0.0f;
            outSkin.xy = restirSkinWeights(pFlags8, outAlbedo, roughness);
            const bool isSyntheticEyeCornea =
                ((pFlags8 & 59u) == 1u) && (((pFlags8 >> 6u) & 3u) == 3u) && (saturate(thin.a) < 0.25f);
            if (outSkin.y > 0.0f || isSyntheticEyeCornea)
            {
                // Small shapes far away turn a lot within a pixel. Spread the highlight over that, or it sparkles.
                // The smaller step on each axis keeps outlines, where the next pixel is another surface, sharp.
                const float3 rawN = decodeOctahedralNormal(thin.rg);
                const int2 lastPx = int2(int(vpW) - 1, int(vpH) - 1);
                const float3 dR = decodeOctahedralNormal(tThinGBuf.Load(int3(min(int2(px) + int2(1, 0), lastPx), 0)).rg) - rawN;
                const float3 dL = decodeOctahedralNormal(tThinGBuf.Load(int3(max(int2(px) - int2(1, 0), int2(0, 0)), 0)).rg) - rawN;
                const float3 dD = decodeOctahedralNormal(tThinGBuf.Load(int3(min(int2(px) + int2(0, 1), lastPx), 0)).rg) - rawN;
                const float3 dU = decodeOctahedralNormal(tThinGBuf.Load(int3(max(int2(px) - int2(0, 1), int2(0, 0)), 0)).rg) - rawN;
                const float turnSq = min(dot(dR, dR), dot(dL, dL)) + min(dot(dD, dD), dot(dU, dU));
                outSkin.z = isSyntheticEyeCornea
                    ? (1e-4f + min(max(turnSq - 0.012f, 0.0f) * 0.12f, 0.05f))
                    : (0.0128f + min(turnSq * 0.25f, 0.18f));
            }
            else if ((pFlags8 & 12u) == 12u && (!outIsPbr || outMetallic < 0.20f) && dxrHairAnisoStrength() > 1e-3f)
            {
                // Negative outSkin.z signals rigged cutout hair cards (scaled by RenderHairAnisoIntensity) to evalRestirLightContribution.
                outSkin.z = -clamp(dxrHairAnisoStrength(), 0.0f, 2.0f);
            }
        }
    }
    return true;
}
)") + std::string(R"(
bool restirIsSlotChanged(uint li)
{
    const uint word = li >> 5u;
    const uint bit  = 1u << (li & 31u);
    const uint4 vec = (word < 4u)  ? uDxrRestirSlotChangedMask
                    : (word < 8u)  ? uDxrRestirSlotChangedMask1
                    : (word < 12u) ? uDxrRestirSlotChangedMask2
                                   : uDxrRestirSlotChangedMask3;
    const uint lane = word & 3u;
    const uint m = (lane == 0u) ? vec.x
                 : (lane == 1u) ? vec.y
                 : (lane == 2u) ? vec.z
                                : vec.w;
    return (m & bit) != 0u;
}

float3 restirShadowRayOrigin(float3 hitWorldPos, float3 worldN, float3 viewDir, float3 lightDir, float viewDist, bool isRigged)
{
    const float ndotv = saturate(dot(worldN, viewDir));
    const float clampedDist = min(viewDist, 32.0f);
    const bool sharpRigBias = isRigged && dxrSkinSharpShadowFloorActive();
    const float baseBias = isRigged
        ? clamp((0.0020f + 0.0035f * (1.0f - ndotv)) * clampedDist, sharpRigBias ? 0.0022f : 0.010f, 0.035f)
        : clamp((0.0008f + 0.0018f * (1.0f - ndotv)) * clampedDist, 0.005f, 0.024f);
    return hitWorldPos + worldN * baseBias + lightDir * (isRigged ? (sharpRigBias ? 0.0018f : 0.006f) : 0.002f);
}

// How far to the side a shadow edge on the body reaches at least. The sun's shadows use the same width:
// ~0.86 mm on BoM/PBR avatars when RenderSkinSharpShadowFloor AND Soft Skin Lighting SSSS are active,
// keeping 2.5 mm on unknown non-PBR Guess avatars or whenever SSSS / sharp shadow floor is disabled.
float restirSkinBlurM(bool isRigged, bool isLegacyGuess)
{
    if (!isRigged)
    {
        return 0.0f;
    }
    const float baseM = (dxrSkinSharpShadowBlurActive() && !isLegacyGuess) ? 0.00086f : 0.0025f;
    return baseM * uDxrSoftShadowParams.x;
}

bool restirInTop4(uint li, uint4 top4)
{
    return (li == top4.x) || (li == top4.y) || (li == top4.z) || (li == top4.w);
}

bool restirSameTop4Set(uint4 a, uint4 b)
{
    if (all(a == b))
    {
        return true;
    }
    return restirInTop4(a.x, b) &&
           restirInTop4(a.y, b) &&
           restirInTop4(a.z, b) &&
           restirInTop4(a.w, b);
}

// Wildfire R154c + Clustered 512-Light DXR: Exact frustum + cone + cookie aware Top-4 deterministic scan
// over the pixel's 16x9x24 cluster light list (returning 4x 16-bit light IDs, 0xFFFFu = empty).
uint4 restirFindDeterministicTop4Lights(
    uint lightCount,
    bool useClustered,
    uint clusterOffset,
    uint effCount,
    float3 posCamRel,
    float3 N,
    float skinScatter)
{
    uint  topIds[4] = { 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu };
    float topSc[4]  = { 0.0f, 0.0f, 0.0f, 0.0f };
    StructuredBuffer<DxrGpuPunctualLight> gLights = ResourceDescriptorHeap[uSrvHeapFrameBase + 8212u];
    StructuredBuffer<uint> gClusterLightIndex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8234u];
    const uint dxrSamplerBankBase = min(uSrvHeapFrameBase >> 15u, 2u) * 16u;
    SamplerState sClampUnbiased = SamplerDescriptorHeap[dxrSamplerBankBase + 8u];
    [loop]
    for (uint idx = 0u; idx < effCount; ++idx)
    {
        const uint li = useClustered ? gClusterLightIndex[clusterOffset + idx] : idx;
        if (li >= lightCount) { continue; }
        const DxrGpuPunctualLight lt = gLights[li];
        const float radius = lt.posCamRelAndRadius.w;
        if (radius <= 1e-4f) { continue; }
        const float3 toL = lt.posCamRelAndRadius.xyz - posCamRel;
        const float distSq = dot(toL, toL);
        const float radSq = radius * radius;
        if (distSq >= radSq) { continue; }
        const float unnormNdotL = dot(N, toL);
        const uint projCode = uint(max(lt.projParams.w, 0.0f) + 0.5f);
        const bool isProjector = ((projCode & 1u) != 0u);
        const float projAmb = isProjector ? saturate(lt.projParams.y) : 0.0f;
        const bool allowBackSkinCand = (skinScatter > 0.0f) && (dxrSkinTransStrength() > 1e-3f);
        if (unnormNdotL <= 0.0f && projAmb <= 1e-4f && !allowBackSkinCand &&
            !(skinScatter > 0.0f && unnormNdotL * unnormNdotL < 0.1225f * distSq) && skinScatter >= 0.0f) { continue; }
        const float invD = rsqrt(max(distSq, 1e-6f));
        const float dist = distSq * invD;
        const float3 L = toL * invD;
        const float dNorm = saturate(dist * rcp(max(radius, 1e-4f)));
        const float d2 = dNorm * dNorm;
        const float edgeWin = saturate(1.0f - d2 * d2);
        const float fallEff = clamp(lt.colorLinearAndFalloff.w, 0.0f, 4.0f);
        const float baseA = 1.0f - saturate((dNorm + fallEff) * rcp(1.0f + fallEff));
        const float dAtten = (baseA * baseA) * (edgeWin * edgeWin) * 2.0f;
        const float baseLuma = dot(max(lt.colorLinearAndFalloff.rgb, 0.0f), float3(0.2126f, 0.7152f, 0.0722f));
        const float ndl = unnormNdotL * invD;
        const float backSkinW = (allowBackSkinCand && ndl < 0.0f) ? (skinScatter * 0.14f * saturate(-ndl)) : 0.0f;
        const float cosW = max(max(saturate(ndl), projAmb * 0.55f),
            max((skinScatter < 0.0f) ? ((ndl < 0.0f) ? -skinScatter * lerp(0.30f, 1.0f, -ndl) : 0.0f)
                                     : skinScatter * 0.22f * saturate(ndl + 0.35f),
                backSkinW));
        const float baseScore = baseLuma * dAtten * cosW;
        // Exact upper-bound cull: coneAtten <= 1 and saturated cookieRgb <= 1, so skip
        // projector matrix math and divergent cookie texture fetches when already beaten by top 4.
        if (baseScore <= topSc[3]) { continue; }
        float coneAtten = 1.0f;
        float3 cookieRgb = float3(1.0f, 1.0f, 1.0f);
        if (isProjector)
        {
            const float3 spotDirN = normalize(lt.spotDirAndCosCutoff.xyz);
            const float4 projClip = mul(lt.worldCamRelToProjUvClip, float4(posCamRel, 1.0f));
            if (projClip.w <= 1e-5f || dot(-L, spotDirN) <= 0.0f) { continue; }
            const float2 projUv = projClip.xy * rcp(projClip.w);
            if (projUv.x <= 0.0f || projUv.x >= 1.0f || projUv.y <= 0.0f || projUv.y >= 1.0f) { continue; }
            const float2 border2 = min(projUv, 1.0f - projUv);
            coneAtten = smoothstep(0.0f, 0.025f, min(border2.x, border2.y));
            const uint cookieSlot = uint(max(lt.projParams.x, 0.0f) + 0.5f);
            if (cookieSlot > 0u)
            {
                Texture2D<float4> cookieTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(cookieSlot, 32767u))];
                const float focusMip = saturate((dist - lt.projParams.z) / max(radius, 0.1f)) * 5.0f;
                const float4 cookieS = cookieTex.SampleLevel(sClampUnbiased, projUv, focusMip);
                cookieRgb = dxrSrgbToLinearRgb(saturate(cookieS.rgb)) * cookieS.a;
            }
            else if (lt.spotDirAndCosCutoff.w > -0.99f)
            {
                const float cosTheta = dot(-L, spotDirN);
                if (cosTheta <= lt.spotDirAndCosCutoff.w) { continue; }
                const float softSpan = max(0.02f, (1.0f - lt.spotDirAndCosCutoff.w) * clamp(0.35f - lt.projParams.z * 0.05f, 0.06f, 0.45f));
                coneAtten *= smoothstep(lt.spotDirAndCosCutoff.w, min(1.0f, lt.spotDirAndCosCutoff.w + softSpan), cosTheta);
            }
        }
        else if (lt.spotDirAndCosCutoff.w > -0.99f)
        {
            const float cosTheta = dot(-L, normalize(lt.spotDirAndCosCutoff.xyz));
            if (cosTheta <= lt.spotDirAndCosCutoff.w) { continue; }
            const float softSpan = max(0.025f, (1.0f - lt.spotDirAndCosCutoff.w) * 0.28f);
            coneAtten = smoothstep(lt.spotDirAndCosCutoff.w, min(1.0f, lt.spotDirAndCosCutoff.w + softSpan), cosTheta);
        }
        const float3 effCol = max(lt.colorLinearAndFalloff.rgb, 0.0f) * cookieRgb * (dAtten * coneAtten);
        const float score = dot(effCol, float3(0.2126f, 0.7152f, 0.0722f)) * cosW;
        if (score > topSc[3])
        {
            if (score > topSc[0])
            {
                topSc[3] = topSc[2]; topIds[3] = topIds[2];
                topSc[2] = topSc[1]; topIds[2] = topIds[1];
                topSc[1] = topSc[0]; topIds[1] = topIds[0];
                topSc[0] = score;    topIds[0] = li;
            }
            else if (score > topSc[1])
            {
                topSc[3] = topSc[2]; topIds[3] = topIds[2];
                topSc[2] = topSc[1]; topIds[2] = topIds[1];
                topSc[1] = score;    topIds[1] = li;
            }
            else if (score > topSc[2])
            {
                topSc[3] = topSc[2]; topIds[3] = topIds[2];
                topSc[2] = score;    topIds[2] = li;
            }
            else
            {
                topSc[3] = score;    topIds[3] = li;
            }
        }
    }
    return uint4(topIds[0], topIds[1], topIds[2], topIds[3]);
}
)") + std::string(R"(
[numthreads(8, 8, 1)]
void CSRestirDiTemporalMain(uint3 dtid : SV_DispatchThreadID)
{
    const uint depthSlot = (uDepthSrvSlot != 0u) ? min(uDepthSrvSlot, 32767u) : 8201u;
    const uint thinSlot  = (uThinGBufSrvSlot != 0u) ? min(uThinGBufSrvSlot, 32767u) : 8202u;
    RWTexture2D<uint4> uRestirTemp = ResourceDescriptorHeap[uSrvHeapFrameBase + 8243u];
    const bool hasTop4Buf = (uDxrClusterAndExtraSlots.x != 0u && uDxrClusterAndExtraSlots.y != 0u);

    uint vpW = uViewportWidth;
    uint vpH = uViewportHeight;
    if (vpW == 0u || vpH == 0u) { uRestirTemp.GetDimensions(vpW, vpH); }
    if (dtid.x >= vpW || dtid.y >= vpH || vpW == 0u || vpH == 0u) { return; }

    const uint maxLightsCap = hasTop4Buf ? 512u : 128u;
    const uint lightCount = min(uint(max(uDxrRestirParams0.x, 0.0f) + 0.5f), maxLightsCap);
    const uint activeLightCount = (uDxrSoftShadowParams.z > 0.5f)
        ? min(uint(uDxrSoftShadowParams.z + 0.5f), lightCount)
        : lightCount;
    float3 hitWorldPos, hitCamRel, worldN, viewDir, baseAlbedo;
    float viewDist, viewZ, roughness, metallic;
    bool isPbr, isRigged, isLegacyGuess;
    float3 skin;
    if (lightCount == 0u || !restirLoadPrimarySurface(
            dtid.xy, vpW, vpH, depthSlot, thinSlot,
            hitWorldPos, hitCamRel, worldN, viewDir, viewDist, viewZ,
            baseAlbedo, roughness, metallic, isPbr, isRigged, isLegacyGuess, skin))
    {
        if (hasTop4Buf)
        {
            RWTexture2D<uint4> uRestirTop4 = ResourceDescriptorHeap[uSrvHeapFrameBase + uDxrClusterAndExtraSlots.y];
            uRestirTop4[dtid.xy] = uint4(0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu);
            uRestirTemp[dtid.xy] = uint4(0x0000FFFFu, 0u, 0u, 0u);
        }
        else
        {
            uRestirTemp[dtid.xy] = uint4(0x000000FFu, 0xFFFFFFFFu, 0u, 0u);
        }
        return;
    }

    const float3 skinForChoice = float3(skin.x, 0.0f, 0.0f);
    const uint geoHint = restirPackGeoHint(viewDist, worldN);
    uint rng = (dtid.x * 1973u) ^ (dtid.y * 9277u) ^ (uDxrFlags.w * 26699u) ^ 0xA511E9B3u;

    // 1. Wildfire R154c Hybrid Top-4: Deterministically select exact cluster Top-4 local lights by true
    // targetPdf (exact projector frustum + cookie + BRDF), shading up to 4 overlapping club lights with
    // 100% noise-free, flicker-free shadows and streaming residual lights #5..#512 into ReSTIR DI.
    uint4 top4Ids = uint4(0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu);
    uint initLight = 0xFFFFu;
    float initWSum = 0.0f;
    float initTargetPdf = 0.0f;
    float3 initL = float3(0.0f, 0.0f, 1.0f);
    float initDist = 0.0f;
    float initClear = 0.0f;

    const bool useClustered = ((uDxrFlags.z & 8u) != 0u);
    uint clusterOffset = 0u;
    uint effCount = lightCount;
    if (useClustered)
    {
        const float2 cUv = (float2(dtid.xy) + 0.5f) / float2(vpW, vpH);
        const uint tx = min(uint(max(floor(saturate(cUv.x) * 16.0f), 0.0f)), 15u);
        const uint ty = min(uint(max(floor(saturate(cUv.y) * 9.0f), 0.0f)), 8u);
        const float cNear = clamp(uDxrRestirParams0.z, 0.05f, 16.0f);
        const float cFar  = max(uDxrRestirParams0.w, 512.0f);
        const float logZ  = log2(max(viewZ, cNear) / cNear) / max(log2(cFar / cNear), 1e-4f);
        const uint tz = min(uint(max(floor(saturate(logZ) * 24.0f), 0.0f)), 23u);
        const uint clusterIdx = (tz * 9u + ty) * 16u + tx;
        StructuredBuffer<uint2> gClusterLightGrid = ResourceDescriptorHeap[uSrvHeapFrameBase + 8233u];
        const uint2 gridEntry = gClusterLightGrid[clusterIdx];
        clusterOffset = gridEntry.x;
        effCount = min(gridEntry.y, 128u);
        if (effCount == 0u)
        {
            if (hasTop4Buf)
            {
                RWTexture2D<uint4> uRestirTop4 = ResourceDescriptorHeap[uSrvHeapFrameBase + uDxrClusterAndExtraSlots.y];
                uRestirTop4[dtid.xy] = uint4(0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu);
                uRestirTemp[dtid.xy] = uint4(0x0000FFFFu, 0u, 0u, geoHint);
            }
            else
            {
                uRestirTemp[dtid.xy] = uint4(0x000000FFu, 0xFFFFFFFFu, 0u, geoHint);
            }
            return;
        }
    }
    StructuredBuffer<uint> gClusterLightIndex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8234u];

    const bool exactEnum = useClustered ? (effCount <= 32u) : (activeLightCount <= 32u && lightCount <= 48u);
    if (exactEnum)
    {
        uint   topIds[4]   = { 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu };
        float  topPdfs[4]  = { 0.0f, 0.0f, 0.0f, 0.0f };
        float3 topLs[4]    = { float3(0.0f, 0.0f, 1.0f), float3(0.0f, 0.0f, 1.0f), float3(0.0f, 0.0f, 1.0f), float3(0.0f, 0.0f, 1.0f) };
        float  topDists[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        float  topClrs[4]  = { 0.0f, 0.0f, 0.0f, 0.0f };

        [loop]
        for (uint idx = 0u; idx < effCount; ++idx)
        {
            const uint li = useClustered ? gClusterLightIndex[clusterOffset + idx] : idx;
            if (li >= lightCount) { continue; }
            float3 cL;
            float cDist, cClear, cPdf;
            (void)evalRestirLightContribution(
                li, hitCamRel, worldN, viewDir, baseAlbedo, roughness, metallic, isPbr, skinForChoice,
                cL, cDist, cClear, cPdf);
            if (cPdf <= 1e-7f) { continue; }

            uint   resId    = 0xFFFFu;
            float  resPdf   = 0.0f;
            float3 resL     = float3(0.0f, 0.0f, 1.0f);
            float  resDist  = 0.0f;
            float  resClear = 0.0f;
            if (cPdf > topPdfs[3])
            {
                resId = topIds[3]; resPdf = topPdfs[3]; resL = topLs[3]; resDist = topDists[3]; resClear = topClrs[3];
                if (cPdf > topPdfs[0])
                {
                    topIds[3] = topIds[2]; topPdfs[3] = topPdfs[2]; topLs[3] = topLs[2]; topDists[3] = topDists[2]; topClrs[3] = topClrs[2];
                    topIds[2] = topIds[1]; topPdfs[2] = topPdfs[1]; topLs[2] = topLs[1]; topDists[2] = topDists[1]; topClrs[2] = topClrs[1];
                    topIds[1] = topIds[0]; topPdfs[1] = topPdfs[0]; topLs[1] = topLs[0]; topDists[1] = topDists[0]; topClrs[1] = topClrs[0];
                    topIds[0] = li;        topPdfs[0] = cPdf;       topLs[0] = cL;       topDists[0] = cDist;       topClrs[0] = cClear;
                }
                else if (cPdf > topPdfs[1])
                {
                    topIds[3] = topIds[2]; topPdfs[3] = topPdfs[2]; topLs[3] = topLs[2]; topDists[3] = topDists[2]; topClrs[3] = topClrs[2];
                    topIds[2] = topIds[1]; topPdfs[2] = topPdfs[1]; topLs[2] = topLs[1]; topDists[2] = topDists[1]; topClrs[2] = topClrs[1];
                    topIds[1] = li;        topPdfs[1] = cPdf;       topLs[1] = cL;       topDists[1] = cDist;       topClrs[1] = cClear;
                }
                else if (cPdf > topPdfs[2])
                {
                    topIds[3] = topIds[2]; topPdfs[3] = topPdfs[2]; topLs[3] = topLs[2]; topDists[3] = topDists[2]; topClrs[3] = topClrs[2];
                    topIds[2] = li;        topPdfs[2] = cPdf;       topLs[2] = cL;       topDists[2] = cDist;       topClrs[2] = cClear;
                }
                else
                {
                    topIds[3] = li;        topPdfs[3] = cPdf;       topLs[3] = cL;       topDists[3] = cDist;       topClrs[3] = cClear;
                }
            }
            else
            {
                resId = li; resPdf = cPdf; resL = cL; resDist = cDist; resClear = cClear;
            }
            if (resId != 0xFFFFu && resPdf > 1e-7f)
            {
                initWSum += resPdf;
                if (restirRand01(rng) * initWSum < resPdf)
                {
                    initLight = resId;
                    initTargetPdf = resPdf;
                    initL = resL;
                    initDist = resDist;
                    initClear = resClear;
                }
            }
        }
        top4Ids = uint4(topIds[0], topIds[1], topIds[2], topIds[3]);
    }
    else
    {
        top4Ids = restirFindDeterministicTop4Lights(lightCount, useClustered, clusterOffset, effCount, hitCamRel, worldN, skin.x);
        if (top4Ids.w != 0xFFFFu)
        {
            const float invSourceScale = float(effCount) / 16.0f;
            [loop]
            for (uint ci = 0u; ci < 16u; ++ci)
            {
                const uint idx = min((ci * effCount + (restirNextRand(rng) % effCount)) / 16u, effCount - 1u);
                const uint li = useClustered ? gClusterLightIndex[clusterOffset + idx] : idx;
                if (li >= lightCount || restirInTop4(li, top4Ids)) { continue; }
                float3 cL;
                float cDist, cClear, cPdf;
                (void)evalRestirLightContribution(
                    li, hitCamRel, worldN, viewDir, baseAlbedo, roughness, metallic, isPbr, skinForChoice,
                    cL, cDist, cClear, cPdf);
                if (cPdf <= 1e-7f) { continue; }
                const float w = cPdf * invSourceScale;
                initWSum += w;
                if (restirRand01(rng) * initWSum < w)
                {
                    initLight = li;
                    initTargetPdf = cPdf;
                    initL = cL;
                    initDist = cDist;
                    initClear = cClear;
                }
            }
        }
    }

)") + std::string(R"(
    // Phase 1 (F4): Exact residual sum in exactEnum mode (global <=32 or cluster <=32);
    // in RIS mode keep a high defensive cap of 512.0 to prevent f16 poisoning in uRestirTemp/uRestirHist.
    const float resMaxWSum = exactEnum ? initWSum : 0.0f;
    float initW = (initLight != 0xFFFFu && initTargetPdf > 1e-6f)
        ? min(initWSum / initTargetPdf, 512.0f)
        : 0.0f;

    // 2. Initial residual visibility check: discard occluded candidates before reservoir sharing.
    if (initLight != 0xFFFFu && initW > 0.0f)
    {
        const float3 shOrig = restirShadowRayOrigin(
            hitWorldPos, restirLitSide(worldN, initL, skin.x), viewDir, initL, viewDist, isRigged);
        const float initEmitRad = clamp((initClear > 0.01f ? initClear * 0.45f : 0.06f) * uDxrSoftShadowParams.x, 0.0f, 0.22f);
        const float initVis = traceDxrPunctualShadowVis(
            shOrig, initL, initDist, initClear, 12u,
            dxrSampleOwenSobol2D(dtid.xy, uDxrFlags.w, 11u), initEmitRad, false, restirSkinBlurM(isRigged, isLegacyGuess));
        if (initVis <= 0.02f)
        {
            initW = 0.0f;
        }
    }

    // 3. Temporal Reservoir Reuse on residual lights (#5..#512) with 512-bit slotChangedMask & specular guards.
    uint outLight = initLight;
    float outPdf = initTargetPdf;
    float combWSum = (initLight != 0xFFFFu) ? (initTargetPdf * initW) : 0.0f;
    uint outM = 1u;

    if (uDxrRestirParams0.y > 0.5f && (!exactEnum || resMaxWSum > 1e-6f))
    {
        Texture2D<float2> tVelocity = ResourceDescriptorHeap[uSrvHeapFrameBase + 8239u];
        Texture2D<uint4>  tPrevHist = ResourceDescriptorHeap[uSrvHeapFrameBase + 8240u];
        const float2 velPx = tVelocity.Load(int3(dtid.xy, 0));
        const float2 prevPosF = float2(dtid.xy) + 0.5f - velPx;
        if (all(isfinite(prevPosF)) &&
            prevPosF.x >= 0.0f && prevPosF.x < float(vpW) &&
            prevPosF.y >= 0.0f && prevPosF.y < float(vpH))
        {
            const int2 prevPx = int2(floor(prevPosF));
            const uint4 prevPack = tPrevHist.Load(int3(prevPx, 0));
            const uint prevLight = prevPack.x & 0xFFFFu;
            const uint prevMRaw = (prevPack.x >> 16u) & 0xFFFFu;
            const float prevW = asfloat(prevPack.y);
            const float prevStoredPdf = asfloat(prevPack.z);
            float prevDist;
            float3 prevN;
            restirUnpackGeoHint(prevPack.w, prevDist, prevN);

            const bool geoOk =
                isfinite(prevDist) && prevDist > 1e-4f &&
                abs(prevDist - viewDist) <= max(viewDist * 0.08f, 0.08f) &&
                dot(prevN, worldN) >= 0.88f;
            if (geoOk && prevMRaw > 0u)
            {
                const uint prevM = min(prevMRaw, 8u);
                if (prevLight >= lightCount)
                {
                    // I12a: Empty temporal reservoir represents valid zero-weight RIS trials;
                    // count prevM in outM so RIS estimation does not bias upward.
                    outM += prevM;
                }
                else if (!restirInTop4(prevLight, top4Ids) &&
                         !restirIsSlotChanged(prevLight) &&
                         isfinite(prevW) && prevW >= 0.0f)
                {
                    float3 pL;
                    float pDist, pClear, pCurrPdf;
                    (void)evalRestirLightContribution(
                        prevLight, hitCamRel, worldN, viewDir, baseAlbedo, roughness, metallic, isPbr, skinForChoice,
                        pL, pDist, pClear, pCurrPdf);
                    // Guard against upward firefly spikes while keeping legitimate PDF drops (including to 0)
                    // so prevM is properly accounted for without upward bias (I12a).
                    const bool pdfSpikeSafe = (prevStoredPdf > 1e-5f) &&
                        (pCurrPdf <= prevStoredPdf * 2.0f + 0.05f);
                    if (pdfSpikeSafe)
                    {
                        const float wPrev = pCurrPdf * prevW * float(prevM);
                        combWSum += wPrev;
                        outM += prevM;
                        if (wPrev > 0.0f && restirRand01(rng) * combWSum < wPrev)
                        {
                            outLight = prevLight;
                            outPdf = pCurrPdf;
                        }
                    }
                }
            }
        }
    }

    float outW = (outLight < lightCount && outPdf > 1e-6f && outM > 0u)
        ? (combWSum / (outPdf * float(outM)))
        : 0.0f;
    if (exactEnum)
    {
        const float maxPhysW = (outPdf > 1e-6f && resMaxWSum > 0.0f)
            ? min(resMaxWSum / outPdf, 512.0f)
            : 0.0f;
        outW = min(outW, maxPhysW);
    }
    else
    {
        outW = min(outW, 512.0f);
    }

    if (hasTop4Buf)
    {
        RWTexture2D<uint4> uRestirTop4 = ResourceDescriptorHeap[uSrvHeapFrameBase + uDxrClusterAndExtraSlots.y];
        uRestirTop4[dtid.xy] = top4Ids;
        const uint packedX16 =
            (outLight & 0xFFFFu) |
            ((min(outM, 16u) & 0xFFFFu) << 16u);
        const uint packedZ16 =
            (f32tof16(clamp(outPdf, 0.0f, 65000.0f)) & 0xFFFFu) |
            ((f32tof16(clamp(resMaxWSum, 0.0f, 65000.0f)) & 0xFFFFu) << 16u);
        uRestirTemp[dtid.xy] = uint4(packedX16, asuint(outW), packedZ16, geoHint);
    }
    else
    {
        const uint packedTop4 =
            (min(top4Ids.x, 0xFFu) & 0xFFu) |
            ((min(top4Ids.y, 0xFFu) & 0xFFu) << 8u) |
            ((min(top4Ids.z, 0xFFu) & 0xFFu) << 16u) |
            ((min(top4Ids.w, 0xFFu) & 0xFFu) << 24u);
        const uint packedX =
            (min(outLight, 0xFFu) & 0xFFu) |
            ((min(outM, 16u) & 0xFFu) << 8u) |
            ((f32tof16(clamp(outPdf, 0.0f, 65000.0f)) & 0xFFFFu) << 16u);
        const uint packedZ =
            (f32tof16(clamp(outW, 0.0f, 65000.0f)) & 0xFFFFu) |
            ((f32tof16(clamp(resMaxWSum, 0.0f, 65000.0f)) & 0xFFFFu) << 16u);
        uRestirTemp[dtid.xy] = uint4(packedX, packedTop4, packedZ, geoHint);
    }
}
)") + std::string(R"(
// The light that the stand-in lamp of a glowing sign sends along -eL to a place sqrt(dSq) away.
// backoff: the last part of the way to the lamp, which belongs to the sign itself and casts no shadow.
float3 dxrGlowStandInLight(DxrGpuEmissiveLight em, float3 eL, float dSq, SamplerState sClampEm, out float backoff)
{
    const float eRad = em.posCamRelAndRadius.w;
    const float eClear = em.colorAndClearance.w;
    bool isPanel = ((em.texSlotAndFlags.y & 4u) != 0u);
    float3 pAxis = float3(0.0f, 0.0f, 1.0f);
    if (isPanel)
    {
        const int px = (int(em.texSlotAndFlags.z & 0xFFFFu) << 16) >> 16;
        const int py = int(em.texSlotAndFlags.z) >> 16;
        const int pz = (int(em.texSlotAndFlags.w & 0xFFFFu) << 16) >> 16;
        pAxis = normalize(float3(float(px), float(py), float(pz)) * (1.0f / 32767.0f) + float3(0.0f, 0.0f, 1e-6f));
    }

    float3 eCol = max(em.colorAndClearance.rgb, 0.0f);
    // SL legacy prims store face tint (Edit -> Texture -> Color) in static vertex COLOR (TYPE_COLOR)
    // while baseColorFactor stays white (1,1,1); read live static vertex color directly from gStaticVb.
    // Fynd 22: Also inspect coplanar static vertex normals (bit 32u) so 45-deg rotated flat neon wall
    // signs (whose world AABB isn't axis-thin) still get a directional panel lobe while cubes/globes stay 360-deg.
    const bool wantVertCol = ((em.texSlotAndFlags.y & 16u) != 0u);
    const bool wantCoplanarPanel = (!isPanel) && ((em.texSlotAndFlags.y & 32u) != 0u);
    if ((wantVertCol || wantCoplanarPanel) && em.geomSpan.z == 1u && em.geomSpan.w >= 3u)
    {
        const uint triCount = max(em.geomSpan.w / 3u, 1u);
        const uint samplePrims[3] = { 0u, triCount >> 1u, triCount - 1u };
        const bool emIsPbr = ((em.texSlotAndFlags.y & 8u) != 0u);
        float3 vColSum = float3(0.0f, 0.0f, 0.0f);
        float  vColCnt = 0.0f;
        float3 refN = float3(0.0f, 0.0f, 0.0f);
        bool allCoplanar = wantCoplanarPanel;
        uint validNCnt = 0u;
        [unroll]
        for (uint vi = 0u; vi < 3u; ++vi)
        {
            const uint idxPos = em.geomSpan.x + samplePrims[vi] * 3u;
            uint vIdx = em.geomSpan.y;
            if (em.geomSpan.x != 0xFFFFFFFFu && idxPos < uDxrGeomCounts.y)
            {
                vIdx = uint(max(int(gStaticIb.Load(idxPos * 4u)) + int(em.geomSpan.y), 0));
            }
            if (vIdx < uDxrGeomCounts.x)
            {
                if (wantVertCol)
                {
                    const float3 vcRaw = unpackRgba8Unorm(gStaticVb.Load(vIdx * 36u + 32u)).rgb;
                    vColSum += emIsPbr ? saturate(vcRaw) : dxrSrgbToLinearRgb(saturate(vcRaw));
                    vColCnt += 1.0f;
                }
                if (allCoplanar)
                {
                    const float3 vnRaw = asfloat(gStaticVb.Load3(vIdx * 36u + 12u));
                    const float vnLenSq = dot(vnRaw, vnRaw);
                    if (vnLenSq > 1e-4f && isfinite(vnLenSq))
                    {
                        const float3 vn = vnRaw * rsqrt(vnLenSq);
                        if (validNCnt == 0u)
                        {
                            refN = vn;
                        }
                        else if (abs(dot(refN, vn)) < 0.92f)
                        {
                            allCoplanar = false;
                        }
                        ++validNCnt;
                    }
                    else
                    {
                        allCoplanar = false;
                    }
                }
            }
        }
        if (wantVertCol && vColCnt > 0.5f)
        {
            eCol *= (vColSum / vColCnt);
        }
        if (allCoplanar && validNCnt >= 2u)
        {
            isPanel = true;
            pAxis = refN;
        }
    }

    // Thin-panel directional lobe: flat wall signs & screens radiate forward from their face
    // instead of 360-deg bleeding sideways along walls and washing out dark clubs.
    const float effClear = isPanel ? min(eClear * 0.25f, 0.25f) : eClear;
    float dirLobe = 1.0f;
    float panelFaceCos = 1.0f;
    if (isPanel)
    {
        panelFaceCos = saturate(abs(dot(pAxis, -eL)));
        dirLobe = lerp(0.10f, 1.0f, pow(panelFaceCos, 0.85f));
    }
    const uint eTexSlot = em.texSlotAndFlags.x;
    if (eTexSlot >= 6u && eTexSlot < 32768u)
    {
        Texture2D<float4> emTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + eTexSlot)];
        uint tw = 0u, th = 0u, tMips = 1u;
        emTex.GetDimensions(0u, tw, th, tMips);
        // 5-tap quincunx linear-first sampling at coarse mip (~8x8..16x16): avoids sRGB-mip-9 gamma
        // crush on sparse neon text and weights dominant hue by chroma so purple neon doesn't turn white.
        const float tapMip = max(float(tMips) - 3.5f, 0.0f);
        const bool isPbrEmTex = ((em.texSlotAndFlags.y & 1u) != 0u);
        const float2 tapUvs[5] = {
            float2(0.50f, 0.50f),
            float2(0.24f, 0.24f),
            float2(0.76f, 0.24f),
            float2(0.24f, 0.76f),
            float2(0.76f, 0.76f)
        };
        float3 linSum = float3(0.0f, 0.0f, 0.0f);
        float3 domSum = float3(0.0f, 0.0f, 0.0f);
        float  domW   = 0.0f;
        float  peakMax = 0.0f;
        [unroll]
        for (uint ti = 0u; ti < 5u; ++ti)
        {
            const float4 sTap = emTex.SampleLevel(sClampEm, tapUvs[ti], tapMip);
            const float aMask = isPbrEmTex ? 1.0f : saturate(sTap.a);
            const float3 tapLin = dxrSrgbToLinearRgb(saturate(sTap.rgb)) * aMask;
            const float tPk = max(tapLin.r, max(tapLin.g, tapLin.b));
            const float tMin = min(tapLin.r, min(tapLin.g, tapLin.b));
            const float tSat = (tPk > 1e-4f) ? saturate((tPk - tMin) / tPk) : 0.0f;
            const float wTap = tPk * (0.35f + 1.65f * tSat);
            linSum += tapLin;
            domSum += tapLin * wTap;
            domW += wTap;
            peakMax = max(peakMax, tPk);
        }
        const float3 linAvg = linSum * 0.20f;
        const float avgPk = max(linAvg.r, max(linAvg.g, linAvg.b));
        if (peakMax > 1e-4f)
        {
            const float cov = saturate(avgPk / peakMax);
            const float effMag = min(avgPk * rcp(max(pow(cov, 0.55f), 0.25f)), peakMax);
            float3 hueDir = (domW > 1e-5f) ? (domSum / domW) : linAvg;
            const float huePk = max(hueDir.r, max(hueDir.g, hueDir.b));
            hueDir = (huePk > 1e-5f) ? (hueDir / huePk) : float3(1.0f, 1.0f, 1.0f);
            eCol *= hueDir * effMag;
        }
        else
        {
            eCol = float3(0.0f, 0.0f, 0.0f);
        }
    }
    const float dSqEff = max(dSq, effClear * effClear * 0.35f);
    const float normD2 = saturate(dSq * rcp(max(eRad * eRad, 1e-6f)));
    const float edgeWin = 1.0f - normD2;
    const float dAtten = (edgeWin * edgeWin) * rcp(1.0f + dSqEff * 1.15f) * 1.15f;
    const float areaScale = clamp(0.65f * sqrt(max(eClear, 0.08f)), 0.28f, 0.90f);
    backoff = isPanel
        ? lerp(eClear + 0.05f, min(eClear * 0.25f, 0.20f) + 0.05f, panelFaceCos)
        : max(eClear + 0.05f, 0.08f);
    return eCol * (dAtten * areaScale * dirLobe);
}

// Above this brightness the light of many signs together is squeezed, more so where there are many lamps.
float dxrGlowSoftKnee(uint lightCount)
{
    const float clubEmDamp = lerp(1.0f, 0.55f, saturate((float(lightCount) - 16.0f) * (1.0f / 64.0f)));
    const float emSoftKnee = 0.34f * clubEmDamp;
    return emSoftKnee;
}
)") + std::string(R"(
[numthreads(8, 8, 1)]
void CSRestirDiSpatialShadeMain(uint3 dtid : SV_DispatchThreadID)
{
    const uint depthSlot = (uDepthSrvSlot != 0u) ? min(uDepthSrvSlot, 32767u) : 8201u;
    const uint thinSlot  = (uThinGBufSrvSlot != 0u) ? min(uThinGBufSrvSlot, 32767u) : 8202u;
    Texture2D<uint4>    tRestirTemp = ResourceDescriptorHeap[uSrvHeapFrameBase + 8242u];
    RWTexture2D<uint4>  uRestirHist = ResourceDescriptorHeap[uSrvHeapFrameBase + 8241u];
    RWTexture2D<float4> uRestirOut  = ResourceDescriptorHeap[uSrvHeapFrameBase + 8245u];
    const bool hasTop4Buf = (uDxrClusterAndExtraSlots.x != 0u && uDxrClusterAndExtraSlots.y != 0u);

    uint vpW = uViewportWidth;
    uint vpH = uViewportHeight;
    if (vpW == 0u || vpH == 0u) { uRestirOut.GetDimensions(vpW, vpH); }
    if (dtid.x >= vpW || dtid.y >= vpH || vpW == 0u || vpH == 0u) { return; }

    const uint maxLightsCap = hasTop4Buf ? 512u : 128u;
    const uint lightCount = min(uint(max(uDxrRestirParams0.x, 0.0f) + 0.5f), maxLightsCap);
    const uint emCount = min(uint(max(uDxrWaterParams.w, 0.0f) + 0.5f), 32u);
    const uint activeLightCount = (uDxrSoftShadowParams.z > 0.5f)
        ? min(uint(uDxrSoftShadowParams.z + 0.5f), lightCount)
        : lightCount;
    const bool fullEnum = (activeLightCount <= 32u && lightCount <= 48u);
    float3 hitWorldPos, hitCamRel, worldN, viewDir, baseAlbedo;
    float viewDist, spatialViewZ, roughness, metallic;
    bool isPbr, isRigged, isLegacyGuess;
    float3 skin;
    if ((lightCount == 0u && emCount == 0u) || !restirLoadPrimarySurface(
            dtid.xy, vpW, vpH, depthSlot, thinSlot,
            hitWorldPos, hitCamRel, worldN, viewDir, viewDist, spatialViewZ,
            baseAlbedo, roughness, metallic, isPbr, isRigged, isLegacyGuess, skin))
    {
        uRestirHist[dtid.xy] = uint4(0xFFFFu, 0u, 0u, 0u);
        uRestirOut[dtid.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    const uint geoHint = restirPackGeoHint(viewDist, worldN);
    float3 outHdr = float3(0.0f, 0.0f, 0.0f);
    uint winLight = 0xFFFFu;
    float winPdf = 0.0f;
    float finalW = 0.0f;
    uint totalM = 1u;

    if (lightCount > 0u)
    {
    const uint4 cPack = tRestirTemp.Load(int3(dtid.xy, 0));
    uint cLight = 0xFFFFu;
    uint cM = 1u;
    float cPdf = 0.0f;
    uint4 cTop4 = uint4(0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu);
    float cW = 0.0f;
    float cMaxWSum = 0.0f;
    if (hasTop4Buf)
    {
        Texture2D<uint4> tRestirTop4 = ResourceDescriptorHeap[uSrvHeapFrameBase + uDxrClusterAndExtraSlots.x];
        cLight = cPack.x & 0xFFFFu;
        cM = max((cPack.x >> 16u) & 0xFFFFu, 1u);
        cW = asfloat(cPack.y);
        cPdf = f16tof32(cPack.z & 0xFFFFu);
        cMaxWSum = f16tof32((cPack.z >> 16u) & 0xFFFFu);
        cTop4 = tRestirTop4.Load(int3(dtid.xy, 0));
    }
    else
    {
        cLight = cPack.x & 0xFFu;
        cM = max((cPack.x >> 8u) & 0xFFu, 1u);
        cPdf = f16tof32((cPack.x >> 16u) & 0xFFFFu);
        cTop4 = uint4(
            cPack.y & 0xFFu,
            (cPack.y >> 8u) & 0xFFu,
            (cPack.y >> 16u) & 0xFFu,
            (cPack.y >> 24u) & 0xFFu);
        cW = f16tof32(cPack.z & 0xFFFFu);
        cMaxWSum = f16tof32((cPack.z >> 16u) & 0xFFFFu);
    }

    // Part 1: Deterministic Exact Top-4 Direct Shadowing (100% noise-free, zero flicker on camera/avatar motion).
    const uint cTopArr[4] = { cTop4.x, cTop4.y, cTop4.z, cTop4.w };
    [unroll]
    for (uint ti = 0u; ti < 4u; ++ti)
    {
        const uint tLight = cTopArr[ti];
        if (tLight >= lightCount)
        {
            break;
        }
        float3 tL;
        float tDist, tClear, tPdf;
        const float3 tRgb = evalRestirLightContribution(
            tLight, hitCamRel, worldN, viewDir, baseAlbedo, roughness, metallic, isPbr, skin,
            tL, tDist, tClear, tPdf);
        if (tPdf > 1e-7f)
        {
            const float3 shOrig = restirShadowRayOrigin(
                hitWorldPos, restirLitSide(worldN, tL, skin.x), viewDir, tL, viewDist, isRigged);
            const float tEmitRad = clamp((tClear > 0.01f ? tClear * 0.45f : 0.06f) * uDxrSoftShadowParams.x, 0.0f, 0.22f);
            const float tVis = traceDxrPunctualShadowVis(
                shOrig, tL, tDist, tClear, 16u,
                dxrSampleOwenSobol2D(dtid.xy, uDxrFlags.w, 12u + ti), tEmitRad, false, restirSkinBlurM(isRigged, isLegacyGuess));
            if (tVis > 0.01f)
            {
                outHdr += tRgb * tVis;
            }
        }
        const float dxrTransStr = dxrSkinTransStrength();
        if (skin.x > 0.0f && dxrTransStr > 1e-3f && isRigged)
        {
            float3 bL;
            float bDist, bClear;
            const float3 bRad = evalRestirBacklitSkinLightRad(tLight, hitCamRel, bL, bDist, bClear);
            if (dot(worldN, bL) < 0.08f && dot(bRad, float3(1.0f, 1.0f, 1.0f)) > 1e-5f)
            {
                float backVis = 0.0f;
                const float thickM = traceDxrSkinThickness(hitWorldPos, worldN, bL, bDist, bClear, backVis);
                if (thickM > 0.0f && backVis > 0.01f)
                {
                    outHdr += baseAlbedo * firedodoSkinTransmissionTerm(worldN, viewDir, bL, thickM) *
                        bRad * (saturate(skin.x) * dxrTransStr * 0.75f * backVis);
                }
            }
        }
    }

    // Part 2: Exact Domain-Matched Balance-Heuristic Pairwise MIS Spatial Reuse for residual lights #5..#512.
    totalM = cM;

    // I12b: In RIS mode (>32 active lights), allow pixels with an empty center reservoir to borrow
    // valid residual lights from neighbors whenever Top-4 is full (residual lights #5+ can exist).
    const bool hasFullTop4 = (cTop4.w < lightCount);
    if (cMaxWSum > 1e-6f || (!fullEnum && (hasFullTop4 || cLight < lightCount)))
    {
        uint rng = (dtid.x * 374761393u) ^ (dtid.y * 668265263u) ^ (uDxrFlags.w * 2246822519u) ^ 0x63D83595u;
        const float2 xiDisk = dxrSampleOwenSobol2D(dtid.xy, uDxrFlags.w, 16u);
        const float baseAngle = xiDisk.y * 6.2831853f;
        const float baseRad = lerp(2.0f, 8.0f, xiDisk.x);
        Texture2D<float4> tThinGBuf = ResourceDescriptorHeap[uSrvHeapFrameBase + thinSlot];
        Texture2D<float>  tDepthNb  = ResourceDescriptorHeap[uSrvHeapFrameBase + depthSlot];
        const bool hasPrimAlbNb = ((uDxrFlags.z & 2u) != 0u);
        Texture2D<float4> tPrimAlbNb = ResourceDescriptorHeap[uSrvHeapFrameBase + 8238u];

        int2   nbCoords[4];
        uint   nbLights[4];
        uint   nbMs[4];
        float  nbWs[4];
        float  nbStoredPdfs[4];
        float  nbRoughs[4];
        float3 nbCamRels[4];
        float3 nbNormals[4];
        uint   nbValidCount = 0u;

        [unroll]
        for (uint ni = 0u; ni < 4u; ++ni)
        {
            const float ang = baseAngle + float(ni) * 1.5707963f + (restirRand01(rng) - 0.5f) * 0.45f;
            const float rad = baseRad * (0.45f + 0.55f * restirRand01(rng));
            float sA, cA;
            sincos(ang, sA, cA);
            const int2 nbPx = int2(dtid.xy) + int2(round(float2(cA, sA) * rad));
            if (nbPx.x < 0 || nbPx.y < 0 || nbPx.x >= int(vpW) || nbPx.y >= int(vpH) ||
                (nbPx.x == int(dtid.x) && nbPx.y == int(dtid.y)))
            {
                continue;
            }
            const uint4 nbPack = tRestirTemp.Load(int3(nbPx, 0));
            uint nbLight = 0xFFFFu;
            uint nbM = 0u;
            float nbStoredPdf = 0.0f;
            uint4 nbTop4 = uint4(0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu);
            float nbW = 0.0f;
            if (hasTop4Buf)
            {
                Texture2D<uint4> tRestirTop4Nb = ResourceDescriptorHeap[uSrvHeapFrameBase + uDxrClusterAndExtraSlots.x];
                nbLight = nbPack.x & 0xFFFFu;
                nbM = (nbPack.x >> 16u) & 0xFFFFu;
                nbW = asfloat(nbPack.y);
                nbStoredPdf = f16tof32(nbPack.z & 0xFFFFu);
                nbTop4 = tRestirTop4Nb.Load(int3(nbPx, 0));
            }
            else
            {
                nbLight = nbPack.x & 0xFFu;
                nbM = (nbPack.x >> 8u) & 0xFFu;
                nbStoredPdf = f16tof32((nbPack.x >> 16u) & 0xFFFFu);
                nbTop4 = uint4(
                    nbPack.y & 0xFFu,
                    (nbPack.y >> 8u) & 0xFFu,
                    (nbPack.y >> 16u) & 0xFFu,
                    (nbPack.y >> 24u) & 0xFFu);
                nbW = f16tof32(nbPack.z & 0xFFFFu);
            }
            float nbDist;
            float3 nbN;
            restirUnpackGeoHint(nbPack.w, nbDist, nbN);
            const float nbRough = saturate(tThinGBuf.Load(int3(nbPx, 0)).b);
            if (nbM == 0u || !restirSameTop4Set(cTop4, nbTop4) ||
                !isfinite(nbDist) || nbDist <= 1e-4f ||
                abs(nbDist - viewDist) > max(viewDist * 0.08f, 0.08f) ||
                dot(nbN, worldN) < 0.90f ||
                abs(nbRough - roughness) > 0.20f)
            {
                continue;
            }
            const float2 nbUv = (float2(nbPx) + 0.5f) / float2(vpW, vpH);
            const float2 nbNdc = float2(nbUv.x * 2.0f - 1.0f, 1.0f - nbUv.y * 2.0f);
            const float nbRawD = tDepthNb.Load(int3(nbPx, 0));
            const float3 nbWorldPos = unprojectDxrPoint(nbNdc, nbRawD);
            nbCoords[nbValidCount] = nbPx;
            nbLights[nbValidCount] = nbLight;
            nbMs[nbValidCount] = nbM;
            nbWs[nbValidCount] = nbW;
            nbStoredPdfs[nbValidCount] = nbStoredPdf;
            nbRoughs[nbValidCount] = nbRough;
            nbCamRels[nbValidCount] = nbWorldPos - uDxrCameraOriginAndRoughCut.xyz;
            nbNormals[nbValidCount] = nbN;
            ++nbValidCount;
        }

        float combWSum = 0.0f;
        float centerMisW = (nbValidCount == 0u) ? 1.0f : 0.0f;
        const float invK = (nbValidCount > 0u) ? (1.0f / float(nbValidCount)) : 1.0f;
        const bool centerHasCand = (cLight < lightCount && !restirInTop4(cLight, cTop4) && isfinite(cW) && cW > 0.0f && cPdf > 1e-7f);

        for (uint vi = 0u; vi < nbValidCount; ++vi)
        {
            const uint nbM = nbMs[vi];
            totalM += nbM;
            const uint nbLight = nbLights[vi];
            const float nbW = nbWs[vi];
            const float nbStoredPdf = nbStoredPdfs[vi];

            if (nbLight < lightCount && !restirInTop4(nbLight, cTop4) &&
                isfinite(nbW) && nbW > 0.0f && nbStoredPdf > 1e-7f)
            {
                float3 nL;
                float nDist, nClear, nPdfAtCenter;
                (void)evalRestirLightContribution(
                    nbLight, hitCamRel, worldN, viewDir, baseAlbedo, roughness, metallic, isPbr, float3(skin.x, 0.0f, 0.0f),
                    nL, nDist, nClear, nPdfAtCenter);
                if (nPdfAtCenter > 1e-7f)
                {
                    const float mNb = (float(nbM) * nbStoredPdf) / max(float(cM) * nPdfAtCenter + float(nbM) * nbStoredPdf, 1e-7f);
                    const float wNb = invK * mNb * nPdfAtCenter * nbW;
                    combWSum += wNb;
                    if (wNb > 0.0f && restirRand01(rng) * combWSum < wNb)
                    {
                        winLight = nbLight;
                        winPdf = nPdfAtCenter;
                    }
                }
            }

            if (centerHasCand)
            {
                // Phase 1 (F12): Evaluate pairwise MIS neighbor target PDF with the neighbor's actual material.
                const float nbVLenSq = dot(nbCamRels[vi], nbCamRels[vi]);
                const float3 nbViewDir = (nbVLenSq > 1e-8f) ? (-nbCamRels[vi] * rsqrt(nbVLenSq)) : viewDir;
                float3 nbAlbedo = float3(0.18f, 0.18f, 0.18f);
                float nbMetallic = 0.0f;
                float nbSkinScatter = 0.0f;
                bool nbIsPbr = false;
                if (hasPrimAlbNb)
                {
                    const float4 nbPrim = tPrimAlbNb.Load(int3(nbCoords[vi], 0));
                    const uint nbFlags8 = uint(nbPrim.a * 255.0f + 0.5f);
                    if ((nbFlags8 & 1u) != 0u)
                    {
                        nbAlbedo = dxrSrgbToLinearRgb(nbPrim.rgb);
                        nbIsPbr = (nbFlags8 & 2u) != 0u;
                        const float nbMetalQ = float((nbFlags8 >> 6u) & 3u) * (1.0f / 3.0f);
                        nbMetallic = nbIsPbr ? nbMetalQ : 0.0f;
                        nbSkinScatter = restirSkinWeights(nbFlags8, nbAlbedo, nbRoughs[vi]).x;
                    }
                }
                float3 cNbL;
                float cNbDist, cNbClear, cPdfAtNb;
                (void)evalRestirLightContribution(
                    cLight, nbCamRels[vi], nbNormals[vi], nbViewDir, nbAlbedo, nbRoughs[vi], nbMetallic, nbIsPbr,
                    float3(nbSkinScatter, 0.0f, 0.0f),
                    cNbL, cNbDist, cNbClear, cPdfAtNb);
                centerMisW += invK * (float(cM) * cPdf) / max(float(cM) * cPdf + float(nbM) * cPdfAtNb, 1e-6f);
            }
        }

        if (centerHasCand)
        {
            const float wC = centerMisW * cPdf * cW;
            combWSum += wC;
            if (wC > 0.0f && restirRand01(rng) * combWSum < wC)
            {
                winLight = cLight;
                winPdf = cPdf;
            }
        }

        if (winLight < lightCount && winPdf > 1e-6f)
        {
            if (cMaxWSum > 1e-6f)
            {
                const float maxPhysW = min(cMaxWSum / winPdf, 512.0f);
                finalW = min(combWSum / winPdf, maxPhysW);
            }
            else
            {
                finalW = min(combWSum / winPdf, 512.0f);
            }
        }

        if (winLight < lightCount && finalW > 0.0f)
        {
            float3 winL;
            float winDist, winClear, winShadePdf;
            const float3 shadeRgb = evalRestirLightContribution(
                winLight, hitCamRel, worldN, viewDir, baseAlbedo, roughness, metallic, isPbr, skin,
                winL, winDist, winClear, winShadePdf);
            if (winShadePdf > 1e-6f)
            {
                const float3 shOrig = restirShadowRayOrigin(
                    hitWorldPos, restirLitSide(worldN, winL, skin.x), viewDir, winL, viewDist, isRigged);
                const float winEmitRad = clamp((winClear > 0.01f ? winClear * 0.45f : 0.06f) * uDxrSoftShadowParams.x, 0.0f, 0.22f);
                const float vis = traceDxrPunctualShadowVis(
                    shOrig, winL, winDist, winClear, 16u,
                    dxrSampleOwenSobol2D(dtid.xy, uDxrFlags.w, 18u), winEmitRad, false, restirSkinBlurM(isRigged, isLegacyGuess));
                if (vis > 0.01f)
                {
                    float3 resRgb = shadeRgb * (vis * finalW);
                    const float resLuma = dot(resRgb, float3(0.2126f, 0.7152f, 0.0722f));
                    const float maxResLuma = (skin.z < -1e-3f) ? 2.5f : (isRigged ? 4.5f : 12.0f);
                    if (resLuma > maxResLuma)
                    {
                        resRgb *= (maxResLuma / resLuma);
                    }
                    outHdr += resRgb;
                }
                else
                {
                    finalW = 0.0f;
                }
            }
        }
    }
    }
)") + std::string(R"(
    // Club-safe directional emissive area-light proxies (1-sample RIS over top 32 emitters).
    if (emCount > 0u)
    {
        StructuredBuffer<DxrGpuEmissiveLight> gEmissiveLights = ResourceDescriptorHeap[uSrvHeapFrameBase + 8197u];
        const uint dxrSamplerBankBaseEm = min(uSrvHeapFrameBase >> 15u, 2u) * 16u;
        SamplerState sClampEm = SamplerDescriptorHeap[dxrSamplerBankBaseEm + 8u];
        uint emRng = dxrSobolHash32(dtid.x ^ (dtid.y * 1973u) ^ (uDxrFlags.w * 9277u) ^ 0x51A7u);

        float emWeightSum = 0.0f;
        float emWinTarget = 0.0f;
        float3 emWinRgb = float3(0.0f, 0.0f, 0.0f);
        float3 emWinRad = float3(0.0f, 0.0f, 0.0f);
        float3 emWinL = float3(0.0f, 0.0f, 1.0f);
        float emWinDist = 0.0f;
        float emWinClear = 0.0f;
        float emWinBackoff = 0.08f;

        for (uint ei = 0u; ei < emCount; ++ei)
        {
            const DxrGpuEmissiveLight em = gEmissiveLights[ei];
            const float eRad = em.posCamRelAndRadius.w;
            const float eClear = em.colorAndClearance.w;
            if (eRad <= 1e-3f) { continue; }
            const float3 toEm = em.posCamRelAndRadius.xyz - hitCamRel;
            const float dSq = dot(toEm, toEm);
            // Never carve a hard circular minDist cutout around the emitter: outward-facing faces on the
            // emitter itself reject via ndl <= 0, while floor/walls right at contact need continuous glow.
            if (dSq <= 0.0025f || dSq >= eRad * eRad) { continue; }
            const float invD = rsqrt(dSq);
            const float3 eL = toEm * invD;
            const float rawNdl = dot(worldN, eL);
            if (rawNdl <= ((skin.x > 0.0f) ? -0.35f : 1e-4f)) { continue; }
            const float ndl = max(rawNdl, 0.0f);

            float eBackoff;
            const float3 eRadEff = dxrGlowStandInLight(em, eL, dSq, sClampEm, eBackoff);
            if (dot(eRadEff, float3(1.0f, 1.0f, 1.0f)) <= 1e-5f) { continue; }

            float3 eLit = float3(0.0f, 0.0f, 0.0f);
            if (isPbr)
            {
                const float3 dc = baseAlbedo * 0.96f * (1.0f - metallic);
                const float3 sc = lerp(float3(0.04f, 0.04f, 0.04f), baseAlbedo, metallic);
                const float NdotV = max(dot(worldN, viewDir), 1e-4f);
                const float3 H = normalize(eL + viewDir);
                const float NdotH = saturate(dot(worldN, H));
                const float VdotH = saturate(dot(viewDir, H));
                const float a = max(roughness * roughness, 0.002f);
                const float a2 = a * a;
                const float dDenom = NdotH * NdotH * (a2 - 1.0f) + 1.0f;
                const float D = a2 / max(3.14159265f * dDenom * dDenom, 1e-6f);
                const float visV = ndl * sqrt(NdotV * NdotV * (1.0f - a2) + a2);
                const float visL = NdotV * sqrt(ndl * ndl * (1.0f - a2) + a2);
                const float Vis = 0.5f / max(visV + visL, 1e-5f);
                const float3 F = sc + (1.0f - sc) * pow(1.0f - VdotH, 5.0f);
                eLit = clamp(ndl * (dc * (1.0f / 3.14159265f) * (1.0f - F) + F * (D * Vis)), 0.0f, 6.0f) * eRadEff;
                if (skin.x > 0.0f)
                {
                    eLit += baseAlbedo * restirSkinScatter(worldN, viewDir, eL, rawNdl, skin.x) * (eRadEff * 0.35f);
                }
            }
            else
            {
                eLit = (baseAlbedo * (ndl * 0.35f)) * eRadEff;
                if (skin.x > 0.0f)
                {
                    eLit += baseAlbedo * restirSkinScatter(worldN, viewDir, eL, rawNdl, skin.x) * (eRadEff * 0.35f);
                }
            }
            const float targetPdf = dot(eLit, float3(0.2126f, 0.7152f, 0.0722f));
            if (targetPdf <= 1e-5f) { continue; }
            emWeightSum += targetPdf;
            if (restirRand01(emRng) * emWeightSum < targetPdf)
            {
                emWinTarget = targetPdf;
                emWinRgb = eLit;
                emWinRad = eRadEff;
                emWinL = eL;
                emWinDist = dSq * invD;
                emWinClear = eClear;
                emWinBackoff = eBackoff;
            }
        }

        if (emWinTarget > 1e-5f && emWeightSum > 0.0f)
        {
            const float3 shOrigEm = restirShadowRayOrigin(hitWorldPos, worldN, viewDir, emWinL, viewDist, isRigged);
            const float eSoftRad = clamp(emWinClear * 0.25f, 0.05f, 0.28f);
            const float eVis = traceDxrPunctualShadowVis(
                shOrigEm, emWinL, emWinDist, max(emWinBackoff, 0.08f), 12u,
                dxrSampleOwenSobol2D(dtid.xy, uDxrFlags.w, 17u), eSoftRad, false, restirSkinBlurM(isRigged, isLegacyGuess));
            if (eVis > 0.01f)
            {
                const float risW = min(emWeightSum / emWinTarget, 3.0f);
                float3 emHdr = emWinRgb * (eVis * risW);
                if (skin.y > 0.0f)
                {
                    // A sign is wide, so its reflection in skin is wide too.
                    const float emSpread = emWinClear / max(emWinDist, 0.05f);
                    emHdr += emWinRad * (eVis * risW * 0.35f * skin.y *
                        firedodoSkinGlossTerm(worldN, viewDir, emWinL, skin.z + min(emSpread * emSpread * 0.25f, 0.30f)));
                }
                else if (skin.x == 0.0f && skin.z > 0.0f)
                {
                    const float emSpread = emWinClear / max(emWinDist, 0.05f);
                    emHdr += emWinRad * (eVis * risW * 0.55f *
                        firedodoEyeGlossTerm(worldN, viewDir, emWinL, skin.z + min(emSpread * emSpread * 0.20f, 0.18f)));
                }
                // Hue-preserving club-safe soft-knee luminance compression: keeps single neon signs crisp & vivid
                // while automatically taming 10-30 overlapping emitters in heavily-lit SL clubs so spotlight
                // shadow contrast is never washed out.
                const float emSoftKnee = dxrGlowSoftKnee(lightCount);
                const float emLumaOut = dot(emHdr, float3(0.2126f, 0.7152f, 0.0722f));
                if (emLumaOut > 1e-5f)
                {
                    const float compressedLuma = emSoftKnee * (emLumaOut / (emLumaOut + emSoftKnee));
                    emHdr *= (compressedLuma / emLumaOut);
                }
                const float maxEmRigLuma = (skin.z < -1e-3f) ? 2.0f : (isRigged ? 3.5f : 1e6f);
                const float emFinalLuma = dot(emHdr, float3(0.2126f, 0.7152f, 0.0722f));
                if (emFinalLuma > maxEmRigLuma)
                {
                    emHdr *= (maxEmRigLuma / emFinalLuma);
                }
                outHdr += emHdr;
            }
        }
    }

    uRestirHist[dtid.xy] = uint4(
        (winLight & 0xFFFFu) | ((min(totalM, 16u) & 0xFFFFu) << 16u),
        asuint(finalW),
        asuint(winPdf),
        geoHint);
    uRestirOut[dtid.xy] = float4(outHdr, 1.0f);
}
)") + std::string(R"(
[numthreads(8, 8, 1)]
void CSRestirDiDenoiseMain(uint3 dtid : SV_DispatchThreadID)
{
    const uint depthSlot = (uDepthSrvSlot != 0u) ? min(uDepthSrvSlot, 32767u) : 8201u;
    const uint thinSlot  = (uThinGBufSrvSlot != 0u) ? min(uThinGBufSrvSlot, 32767u) : 8202u;
    Texture2D<float>    tDepth   = ResourceDescriptorHeap[uSrvHeapFrameBase + depthSlot];
    Texture2D<float4>   tThin    = ResourceDescriptorHeap[uSrvHeapFrameBase + thinSlot];
    Texture2D<float4>   tRawDi   = ResourceDescriptorHeap[uSrvHeapFrameBase + 8244u];
    RWTexture2D<float4> uOutDi   = ResourceDescriptorHeap[uSrvHeapFrameBase + 8246u];
    const bool hasPrimAlb = ((uDxrFlags.z & 2u) != 0u);
    Texture2D<float4>   tPrimAlb = ResourceDescriptorHeap[uSrvHeapFrameBase + 8238u];

    uint vpW = uViewportWidth;
    uint vpH = uViewportHeight;
    if (vpW == 0u || vpH == 0u) { uOutDi.GetDimensions(vpW, vpH); }
    if (dtid.x >= vpW || dtid.y >= vpH || vpW == 0u || vpH == 0u) { return; }

    const int2 px = int2(dtid.xy);
    const int2 maxC = int2(int(vpW) - 1, int(vpH) - 1);
    const float rawD = tDepth.Load(int3(px, 0));
    const bool reverseZ = ((uDxrFlags.x & 1u) != 0u);
    if (reverseZ ? (rawD <= 1e-6f) : (rawD >= 0.999999f))
    {
        uOutDi[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    const float4 cSample = tRawDi.Load(int3(px, 0));
    const float4 cThin = tThin.Load(int3(px, 0));
    const float3 cN = decodeOctahedralNormal(cThin.rg);
    const float cRough = saturate(cThin.b);
    // Dark-Scene Glossy Fix: On glossy dielectrics (e.g. dark brown ceramic vases), GGX specular is
    // albedo-independent F0; raising the demodulation floor with smoothness prevents 16x amplification
    // of specular shadow noise while preserving 0.06 crisp diffuse demodulation on matte walls.
    const float cGloss = 1.0f - saturate(cRough * 1.6f);
    const float cDemodFloor = lerp(0.06f, 0.22f, cGloss * cGloss);
    const float4 cPrimSample = hasPrimAlb ? tPrimAlb.Load(int3(px, 0)) : float4(1.0f, 1.0f, 1.0f, 0.0f);
    const uint cFlags8 = hasPrimAlb ? uint(cPrimSample.a * 255.0f + 0.5f) : 0u;
    const bool cIsEyeCornea = hasPrimAlb &&
        (((cFlags8 & 59u) == 1u) && (((cFlags8 >> 6u) & 3u) == 3u) && (saturate(cThin.a) < 0.25f));
    const float3 cAlb = hasPrimAlb
        ? max(dxrSrgbToLinearRgb(saturate(cPrimSample.rgb)), float3(cDemodFloor, cDemodFloor, cDemodFloor))
        : float3(1.0f, 1.0f, 1.0f);
    const float3 cDemod = all(isfinite(cSample)) ? min(max(cSample.rgb, 0.0f) / cAlb, float3(40.0f, 40.0f, 40.0f)) : float3(0.0f, 0.0f, 0.0f);
    const float3 lumaW = float3(0.2126f, 0.7152f, 0.0722f);

    // Phase 2 + Dark-Scene Firefly Fix: Center-excluded 8-neighbor bilateral moments.
    // Excluding (0,0) prevents a single-pixel firefly X from inflating mean + k*std above X itself,
    // and luminance-relative floors stay effective on dark midnight surfaces (L ~ 0.01-0.05).
    float m1L = 0.0f;
    float m2L = 0.0f;
    float mW  = 0.0f;
    uint nbValidCnt = 0u;
    [unroll]
    for (int fy = -1; fy <= 1; ++fy)
    {
        [unroll]
        for (int fx = -1; fx <= 1; ++fx)
        {
            if (fx == 0 && fy == 0) { continue; }
            const int2 nb = clamp(px + int2(fx, fy), int2(0, 0), maxC);
            const float nbD = tDepth.Load(int3(nb, 0));
            if (reverseZ ? (nbD <= 1e-6f) : (nbD >= 0.999999f)) { continue; }
            const float depthDiff = abs(nbD - rawD) / max(abs(rawD), 1e-4f);
            if (depthDiff > 0.035f) { continue; }
            const float4 nbThinStat = tThin.Load(int3(nb, 0));
            const float3 nbNStat = decodeOctahedralNormal(nbThinStat.rg);
            const float nbRoughStat = saturate(nbThinStat.b);
            const float wStat = pow(saturate(dot(nbNStat, cN)), 8.0f) * exp(-abs(nbRoughStat - cRough) * 5.0f);
            if (wStat <= 0.05f) { continue; }
            const float4 nbCol = tRawDi.Load(int3(nb, 0));
            if (!all(isfinite(nbCol))) { continue; }
            const float nbGlossStat = 1.0f - saturate(nbRoughStat * 1.6f);
            const float nbFloorStat = lerp(0.06f, 0.22f, nbGlossStat * nbGlossStat);
            const float3 nbAlb = hasPrimAlb
                ? max(dxrSrgbToLinearRgb(saturate(tPrimAlb.Load(int3(nb, 0)).rgb)), float3(nbFloorStat, nbFloorStat, nbFloorStat))
                : float3(1.0f, 1.0f, 1.0f);
            const float3 nbDemod = min(max(nbCol.rgb, 0.0f) / nbAlb, float3(40.0f, 40.0f, 40.0f));
            const float l = dot(nbDemod, lumaW);
            m1L += l * wStat;
            m2L += (l * l) * wStat;
            mW += wStat;
            ++nbValidCnt;
        }
    }
    const float cLuma = dot(cDemod, lumaW);
    const float meanL = (mW > 0.25f) ? (m1L / mW) : cLuma;
    const float stdL  = sqrt(max((mW > 0.25f) ? (m2L / mW - meanL * meanL) : 0.0f, 0.0f));
    // Require >= 3 similar-surface neighbors for tight clamping; on sparse/curved silhouettes (hair,
    // attachments) fall back to relaxed neighbor bounds or a safe hard cap instead of 1e6f bypass.
    float fireflyCap = (mW >= 1.25f && nbValidCnt >= 3u)
        ? (max(meanL + 2.2f * stdL, meanL * 1.85f) + 0.012f)
        : ((nbValidCnt > 0u && mW > 0.10f)
            ? (max(meanL + 2.5f * stdL, meanL * 2.25f) + 0.15f)
            : 1.8f);
    if (cIsEyeCornea)
    {
        fireflyCap = max(fireflyCap, 16.0f);
    }
    const float3 cClamped = (cLuma > fireflyCap && cLuma > 1e-5f) ? (cDemod * (fireflyCap / cLuma)) : cDemod;
    if (cIsEyeCornea && (cLuma > max(meanL * 1.35f + 0.04f, 0.20f) || cLuma > 0.55f))
    {
        // Preserve crisp 1-4 px cornea catchlights on dark iris/pupil without 5x5 spatial smearing.
        uOutDi[px] = float4(cClamped * cAlb, cSample.a);
        return;
    }
    const float cClampedL = min(cLuma, fireflyCap);
    const float sigmaL = 2.4f * stdL + max(meanL * 0.18f, 0.012f);

    const float k[5] = { 0.0625f, 0.25f, 0.375f, 0.25f, 0.0625f };
    float3 sumDemod = float3(0.0f, 0.0f, 0.0f);
    float sumW = 0.0f;

    [unroll]
    for (int dy = -2; dy <= 2; ++dy)
    {
        const float ky = k[dy + 2];
        [unroll]
        for (int dx = -2; dx <= 2; ++dx)
        {
            const int2 nb = clamp(px + int2(dx, dy), int2(0, 0), maxC);
            const float nbD = tDepth.Load(int3(nb, 0));
            if (reverseZ ? (nbD <= 1e-6f) : (nbD >= 0.999999f)) { continue; }
            const float depthDiff = abs(nbD - rawD) / max(abs(rawD), 1e-4f);
            if (depthDiff > 0.035f) { continue; }
            const float4 nbThin = tThin.Load(int3(nb, 0));
            const float3 nbN = decodeOctahedralNormal(nbThin.rg);
            const float nbRough = saturate(nbThin.b);
            const float wN = pow(saturate(dot(nbN, cN)), 18.0f);
            const float wR = exp(-abs(nbRough - cRough) * 6.5f);
            const float wD = exp(-depthDiff * 65.0f);
            const float4 nbCol = tRawDi.Load(int3(nb, 0));
            if (!all(isfinite(nbCol))) { continue; }
            const float nbGloss = 1.0f - saturate(nbRough * 1.6f);
            const float nbFloor = lerp(0.06f, 0.22f, nbGloss * nbGloss);
            const float3 nbAlb = hasPrimAlb
                ? max(dxrSrgbToLinearRgb(saturate(tPrimAlb.Load(int3(nb, 0)).rgb)), float3(nbFloor, nbFloor, nbFloor))
                : float3(1.0f, 1.0f, 1.0f);
            float3 nbDemod = min(max(nbCol.rgb, 0.0f) / nbAlb, float3(40.0f, 40.0f, 40.0f));
            const float nbL = dot(nbDemod, lumaW);
            if (nbL > fireflyCap && nbL > 1e-5f) { nbDemod *= (fireflyCap / nbL); }
            const float wL = exp(-abs(min(nbL, fireflyCap) - cClampedL) / sigmaL);
            const float w = k[dx + 2] * ky * wN * wR * wD * wL;
            if (w > 1e-6f)
            {
                sumDemod += nbDemod * w;
                sumW += w;
            }
        }
    }
    const float3 outDemod = (sumW > 1e-5f) ? (sumDemod / sumW) : cClamped;
    uOutDi[px] = float4(outDemod * cAlb, cSample.a);
}
)") + std::string(R"(
// ============================================================================
// Wildfire Path Tracing Phase 2: ReSTIR GI Temporal & Spatial Resampling
// ============================================================================
bool restirGiLoadPrimarySurface(
    uint2 px,
    uint vpW,
    uint vpH,
    uint depthSlot,
    uint thinSlot,
    bool loadMaterialFlags,
    bool loadPrimaryAlbedo,
    out float3 outHitWorldPos,
    out float3 outHitCamRel,
    out float3 outWorldN,
    out float3 outViewDir,
    out float outViewDist,
    out bool outIsRigged,
    out bool outIsRiggedCutout,
    out float3 outPrimaryAlbedo)
{
    outHitWorldPos = float3(0.0f, 0.0f, 0.0f);
    outHitCamRel = float3(0.0f, 0.0f, 0.0f);
    outWorldN = float3(0.0f, 0.0f, 1.0f);
    outViewDir = float3(0.0f, 0.0f, 1.0f);
    outViewDist = 0.0f;
    outIsRigged = false;
    outIsRiggedCutout = false;
    outPrimaryAlbedo = float3(0.18f, 0.18f, 0.18f);

    Texture2D<float>  tDepth    = ResourceDescriptorHeap[uSrvHeapFrameBase + depthSlot];
    Texture2D<float4> tThinGBuf = ResourceDescriptorHeap[uSrvHeapFrameBase + thinSlot];
    const float rawDepth = tDepth.Load(int3(px, 0));
    const bool reverseZ = ((uDxrFlags.x & 1u) != 0u);
    const bool isSky = reverseZ ? (rawDepth <= 1e-6f) : (rawDepth >= 0.999999f);
    if (isSky)
    {
        return false;
    }

    const float4 thin = tThinGBuf.Load(int3(px, 0));
    float3 worldN = decodeOctahedralNormal(thin.rg);
    const float2 uv = (float2(px) + 0.5f) / float2(vpW, vpH);
    const float2 ndcXy = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    const float3 nearWorldPos = unprojectDxrPoint(ndcXy, reverseZ ? 1.0f : 0.0f);
    const float3 hitWorldPos  = unprojectDxrPoint(ndcXy, rawDepth);

    const float3 viewRayVec = hitWorldPos - nearWorldPos;
    const float viewDist = sqrt(max(dot(viewRayVec, viewRayVec), 1e-8f));
    const float3 dxrViewDir = -viewRayVec / viewDist;
    {
        float dxrNv = dot(worldN, dxrViewDir);
        if (dxrNv < -0.50f)
        {
            worldN = -worldN;
            dxrNv = -dxrNv;
        }
        if (dxrNv < 0.03f)
        {
            const float3 projN = worldN - dxrViewDir * (dxrNv - 0.03f);
            const float projLenSq = dot(projN, projN);
            worldN = (projLenSq > 1e-8f && isfinite(projLenSq)) ? (projN * rsqrt(projLenSq)) : dxrViewDir;
        }
    }

    outHitWorldPos = hitWorldPos;
    outHitCamRel = hitWorldPos - uDxrCameraOriginAndRoughCut.xyz;
    outWorldN = worldN;
    outViewDir = dxrViewDir;
    outViewDist = viewDist;

    if (loadMaterialFlags && (uDxrFlags.z & 2u) != 0u)
    {
        Texture2D<float4> tPrimaryAlbedo = ResourceDescriptorHeap[uSrvHeapFrameBase + 8238u];
        const float4 primGbuf = tPrimaryAlbedo.Load(int3(px, 0));
        const uint pFlags8 = uint(primGbuf.a * 255.0f + 0.5f);
        if ((pFlags8 & 1u) != 0u)
        {
            outIsRigged = (pFlags8 & 4u) != 0u;
            outIsRiggedCutout = (pFlags8 & 12u) == 12u;
            if (loadPrimaryAlbedo)
            {
                const float roughness = saturate(thin.b);
                const float mirrorMetallic = saturate(thin.a);
                const bool isMirrorHintPx = (roughness <= 0.18f && mirrorMetallic >= 0.50f && mirrorMetallic < 0.90f);
                const float effMirrorMetallic = isMirrorHintPx ? max(mirrorMetallic, 0.85f) : mirrorMetallic;
                const bool isPbr = (pFlags8 & 2u) != 0u;
                const float gbufMetal = float((pFlags8 >> 6u) & 3u) * (1.0f / 3.0f);
                const float primMetallic = isMirrorHintPx ? effMirrorMetallic : (isPbr ? gbufMetal : 0.0f);
                outPrimaryAlbedo = dxrSrgbToLinearRgb(primGbuf.rgb) * (1.0f - primMetallic);
            }
        }
    }
    return true;
}

float restirGiEvalSampleAtSurface(
    RestirGiReservoir res,
    float3 surfCamRel,
    float3 surfN,
    out float3 outDir,
    out float outCos)
{
    outDir = float3(0.0f, 0.0f, 1.0f);
    outCos = 0.0f;
    const float luma = dot(res.radiance, float3(0.2126f, 0.7152f, 0.0722f));
    if (res.M == 0u || !isfinite(luma) || luma <= 1e-6f)
    {
        return 0.0f;
    }
    if (res.kind == kRestirGiKindLocal)
    {
        const float3 v = res.hitPosCamRel - surfCamRel;
        const float dSq = dot(v, v);
        if (!isfinite(dSq) || dSq <= 1e-6f)
        {
            return 0.0f;
        }
        outDir = v * rsqrt(dSq);
        outCos = dot(surfN, outDir);
        if (outCos <= 0.01f)
        {
            outCos = 0.0f;
            return 0.0f;
        }
        const float cosPhi = dot(res.hitN, -outDir);
        if (cosPhi <= 0.005f)
        {
            outCos = 0.0f;
            return 0.0f;
        }
        return luma * outCos;
    }
    // SKY_MISS or FAR_HIT: directional sample stored in res.hitN
    outDir = res.hitN;
    outCos = dot(surfN, outDir);
    if (outCos <= 0.01f)
    {
        outCos = 0.0f;
        return 0.0f;
    }
    return luma * outCos;
}

// Solid-angle Jacobian |d omega_dst / d omega_src| for shifting secondary hit x_s from src to dst.
// Symmetric acceptance (both src and dst checked identically) and symmetric clamping to [0.1, 10.0]
// satisfy J(src->dst) > 0 <=> J(dst->src) > 0 and J(src->dst) * J(dst->src) == 1.0 everywhere,
// preserving exact GRIS pairwise MIS symmetry while eliminating Jacobian fireflies near tight corners.
float restirGiEvalJacobian(
    RestirGiReservoir res,
    float3 srcCamRel,
    float3 srcN,
    float3 dstCamRel,
    float3 dstN)
{
    if (res.kind != kRestirGiKindLocal)
    {
        return (dot(srcN, res.hitN) > 0.01f && dot(dstN, res.hitN) > 0.01f) ? 1.0f : 0.0f;
    }
    const float3 vSrc = res.hitPosCamRel - srcCamRel;
    const float3 vDst = res.hitPosCamRel - dstCamRel;
    const float dSrcSq = dot(vSrc, vSrc);
    const float dDstSq = dot(vDst, vDst);
    if (!isfinite(dSrcSq) || !isfinite(dDstSq) || dSrcSq < 0.0025f || dDstSq < 0.0025f)
    {
        return 0.0f;
    }
    const float3 dirSrc = vSrc * rsqrt(dSrcSq);
    const float3 dirDst = vDst * rsqrt(dDstSq);
    if (dot(srcN, dirSrc) <= 0.01f || dot(dstN, dirDst) <= 0.01f)
    {
        return 0.0f;
    }
    const float cosPhiSrc = dot(res.hitN, -dirSrc);
    const float cosPhiDst = dot(res.hitN, -dirDst);
    if (cosPhiSrc <= 0.05f || cosPhiDst <= 0.05f)
    {
        return 0.0f;
    }
    const float rawJ = (cosPhiDst / cosPhiSrc) * (max(dSrcSq, 0.01f) / max(dDstSq, 0.01f));
    return isfinite(rawJ) ? clamp(rawJ, 0.1f, 10.0f) : 0.0f;
}
)") + std::string(R"(
[numthreads(8, 8, 1)]
void CSRestirGiTemporalMain(uint3 dtid : SV_DispatchThreadID)
{
    const uint restirGiSlotBase = uint(max(uDxrAirLight.w, 0.0f) + 0.5f);
    if (restirGiSlotBase == 0u)
    {
        return;
    }
    const uint depthSlot = (uDepthSrvSlot != 0u) ? min(uDepthSrvSlot, 32767u) : 8201u;
    const uint thinSlot  = (uThinGBufSrvSlot != 0u) ? min(uThinGBufSrvSlot, 32767u) : 8202u;
    RWTexture2D<uint4> uGiTemp = ResourceDescriptorHeap[uSrvHeapFrameBase + restirGiSlotBase + 3u];

    uint vpW = uViewportWidth;
    uint vpH = uViewportHeight;
    if (vpW == 0u || vpH == 0u) { uGiTemp.GetDimensions(vpW, vpH); }
    if (dtid.x >= vpW || dtid.y >= vpH || vpW == 0u || vpH == 0u) { return; }

    const uint4 initPack = uGiTemp[dtid.xy];
    RestirGiReservoir initRes = restirGiUnpackReservoir(initPack);
    if (initRes.M == 0u)
    {
        uGiTemp[dtid.xy] = uint4(0u, 0u, 0u, 0u);
        return;
    }

    float3 hitWorldPos, hitCamRel, worldN, viewDir, primAlbedo;
    float viewDist;
    bool isRigged, isRiggedCutout;
    if (!restirGiLoadPrimarySurface(
            dtid.xy, vpW, vpH, depthSlot, thinSlot, false, false,
            hitWorldPos, hitCamRel, worldN, viewDir, viewDist, isRigged, isRiggedCutout, primAlbedo))
    {
        uGiTemp[dtid.xy] = uint4(0u, 0u, 0u, 0u);
        return;
    }

    const bool histValid = ((uDxrRadCacheParams.z & 1024u) != 0u);
    const uint rawMaxM = (uDxrRadCacheParams.z >> 11u) & 31u;
    const uint maxM = clamp(rawMaxM > 0u ? rawMaxM : 12u, 4u, 16u);
    if (!histValid)
    {
        return;
    }

    // prevCamOrigin - curCamOrigin packed in unused push constants b0[1,2,5] during Temporal dispatch
    const float cdX = asfloat(uReflUavSlot);
    const float cdY = asfloat(uShadowUavSlot);
    const float cdZ = asfloat(uInstanceCount);
    const float3 camDelta = float3(
        isfinite(cdX) ? cdX : 0.0f,
        isfinite(cdY) ? cdY : 0.0f,
        isfinite(cdZ) ? cdZ : 0.0f);

    Texture2D<float2> tVelocity  = ResourceDescriptorHeap[uSrvHeapFrameBase + 8239u];
    Texture2D<uint4>  tGiHist    = ResourceDescriptorHeap[uSrvHeapFrameBase + restirGiSlotBase + 0u];
    Texture2D<uint>   tGiPrevGeo = ResourceDescriptorHeap[uSrvHeapFrameBase + restirGiSlotBase + 4u];

    const float2 velPx = tVelocity.Load(int3(dtid.xy, 0));
    const float2 prevPosF = float2(dtid.xy) + 0.5f - velPx;
    if (!all(isfinite(prevPosF)) ||
        prevPosF.x < 0.0f || prevPosF.x >= float(vpW) ||
        prevPosF.y < 0.0f || prevPosF.y >= float(vpH))
    {
        return;
    }

    const float expectedPrevDist = length(hitCamRel - camDelta);
    const float giNdotv = saturate(abs(dot(worldN, viewDir)));
    const float distTol = max(expectedPrevDist * (0.08f + 0.12f * (1.0f - giNdotv)), 0.08f);
    int2 prevPx = int2(floor(prevPosF));
    float prevDist;
    float3 prevN;
    restirUnpackGeoHint(tGiPrevGeo.Load(int3(prevPx, 0)), prevDist, prevN);
    bool geoOk =
        isfinite(prevDist) && prevDist > 1e-4f &&
        abs(prevDist - expectedPrevDist) <= distTol &&
        dot(prevN, worldN) >= 0.80f;
    // Fast-path fallback to the other 3 corners of the 2x2 bilinear footprint on subpixel edge misses
    // (0 extra reads on steady interiors; preserves temporal reuse along thin geometry during camera rotation).
    if (!geoOk)
    {
        const int2 basePx = int2(floor(prevPosF - 0.5f));
        float bestErr = 1e30f;
        [unroll]
        for (int cy = 0; cy <= 1; ++cy)
        {
            [unroll]
            for (int cx = 0; cx <= 1; ++cx)
            {
                const int2 candPx = basePx + int2(cx, cy);
                if ((candPx.x == prevPx.x && candPx.y == prevPx.y) ||
                    candPx.x < 0 || candPx.y < 0 || candPx.x >= int(vpW) || candPx.y >= int(vpH))
                {
                    continue;
                }
                float cDist;
                float3 cN;
                restirUnpackGeoHint(tGiPrevGeo.Load(int3(candPx, 0)), cDist, cN);
                const float dErr = abs(cDist - expectedPrevDist);
                if (isfinite(cDist) && cDist > 1e-4f && dErr <= distTol && dot(cN, worldN) >= 0.80f && dErr < bestErr)
                {
                    bestErr = dErr;
                    prevPx = candPx;
                    geoOk = true;
                }
            }
        }
    }
    if (!geoOk)
    {
        return;
    }

    RestirGiReservoir prevRes = restirGiUnpackReservoir(tGiHist.Load(int3(prevPx, 0)));
    if (prevRes.M == 0u)
    {
        return;
    }

    if (prevRes.kind == kRestirGiKindLocal)
    {
        prevRes.hitPosCamRel += camDelta;
        if (max(abs(prevRes.hitPosCamRel.x), max(abs(prevRes.hitPosCamRel.y), abs(prevRes.hitPosCamRel.z))) > 127.5f)
        {
            return;
        }
    }

    float3 initDir, prevDir;
    float initCos, prevCos;
    const float initPdf = restirGiEvalSampleAtSurface(initRes, hitCamRel, worldN, initDir, initCos);
    const float prevPdf = restirGiEvalSampleAtSurface(prevRes, hitCamRel, worldN, prevDir, prevCos);
    const bool initValid = (initPdf > 1e-6f && initRes.W > 0.0f);
    const float prevLuma = dot(prevRes.radiance, float3(0.2126f, 0.7152f, 0.0722f));
    const bool prevIsZero = (prevLuma <= 1e-6f || prevRes.W <= 0.0f);
    if (!prevIsZero && prevPdf <= 1e-6f)
    {
        // Secondary hit shifted behind surface or became back-facing; discard stale history sample.
        return;
    }

    // Unbiased sample-independent temporal window: time-based maxM (~0.2 s wall-clock, clamped [4, 16])
    // plus club-safe local-light change damping via slotChangedMask (never conditioned on noisy initE).
    uint prevM = min(prevRes.M, max(maxM - 1u, 1u));
    const uint4 anyChangedVec =
        uDxrRestirSlotChangedMask | uDxrRestirSlotChangedMask1 |
        uDxrRestirSlotChangedMask2 | uDxrRestirSlotChangedMask3;
    if ((anyChangedVec.x | anyChangedVec.y | anyChangedVec.z | anyChangedVec.w) != 0u)
    {
        prevM = min(prevM, max(2u, maxM >> 2u));
    }
    const float initE = initValid ? (initPdf * initRes.W) : 0.0f;
    const float prevE = (!prevIsZero && prevPdf > 1e-6f) ? (prevPdf * prevRes.W) : 0.0f;

    const uint outM = min(1u + prevM, maxM);
    const float outDarkSteps = clamp(
        (prevRes.darkSteps * float(prevM) + initRes.darkSteps) / float(prevM + 1u), -4.0f, 20.0f);
    const float wInit = initE;
    const float wPrev = float(prevM) * prevE;
    const float wSum = wInit + wPrev;

    uint rng = (dtid.x * 1973u) ^ (dtid.y * 9277u) ^ (uDxrFlags.w * 26699u) ^ 0x5B31C2A7u;
    RestirGiReservoir outRes = initRes;
    bool pickedPrev = false;
    if (wSum > 0.0f)
    {
        float winPdf = initPdf;
        if (wPrev > 0.0f && restirRand01(rng) * wSum < wPrev)
        {
            outRes = prevRes;
            winPdf = prevPdf;
            pickedPrev = true;
        }
        outRes.W = (winPdf > 1e-6f) ? min(wSum / (float(outM) * winPdf), 256.0f) : 0.0f;
    }
    else
    {
        outRes.radiance = float3(0.0f, 0.0f, 0.0f);
        outRes.W = 0.0f;
    }
    outRes.M = outM;
    outRes.freshThisFrame = !pickedPrev && initRes.freshThisFrame;
    outRes.darkSteps = outDarkSteps;
    uGiTemp[dtid.xy] = restirGiPackReservoir(outRes);
}
)") + std::string(R"(
bool restirGiTraceVisibilityOccluded(
    RestirGiReservoir res,
    float3 visOrig,
    float visTMin,
    float bounceMaxDist,
    uint maxVisSteps,
    uint2 dtidXY,
    uint sobolDim)
{
    bool traceVis = false;
    RayDesc visRay;
    visRay.Origin = visOrig;
    visRay.Direction = float3(0.0f, 0.0f, 1.0f);
    visRay.TMin = visTMin;
    visRay.TMax = bounceMaxDist;

    if (res.kind == kRestirGiKindLocal)
    {
        const float3 targetWorld = res.hitPosCamRel + uDxrCameraOriginAndRoughCut.xyz + res.hitN * 0.015f;
        const float3 toTarget = targetWorld - visOrig;
        const float targetDist = length(toTarget);
        const float safeTMax = targetDist - max(0.020f, targetDist * 0.002f);
        if (targetDist > 0.025f && safeTMax > visTMin + 0.002f)
        {
            visRay.Direction = toTarget / targetDist;
            visRay.TMax = safeTMax;
            traceVis = true;
        }
    }
    else if (res.kind == kRestirGiKindSky)
    {
        visRay.Direction = res.hitN;
        visRay.TMax = bounceMaxDist;
        traceVis = true;
    }
    else
    {
        const float safeFarTMax = res.farHitT * 0.94f - 0.05f;
        if (safeFarTMax > visTMin + 0.002f)
        {
            visRay.Direction = res.hitN;
            visRay.TMax = min(safeFarTMax, bounceMaxDist);
            traceVis = true;
        }
    }

    if (!traceVis)
    {
        return false;
    }
    FIREDODO_RAYQUERY rqGiVis;
    rqGiVis.TraceRayInline(
        gSceneTlas,
        RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | FIREDODO_RAY_FLAG_SEC_OMM,
        0x01u,
        visRay);
    uint vSteps = 0u;
    const float vStochU = dxrSampleOwenSobol2D(dtidXY, uDxrFlags.w, sobolDim).x;
    while (rqGiVis.Proceed() && vSteps < maxVisSteps)
    {
        ++vSteps;
        if (rqGiVis.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE)
        {
            if (evaluateDxrCandidateAlphaPassed(
                    rqGiVis.CandidateInstanceID(),
                    rqGiVis.CandidatePrimitiveIndex(),
                    rqGiVis.CandidateTriangleBarycentrics(),
                    rqGiVis.CandidateObjectToWorld3x4(),
                    frac(vStochU + float(vSteps) * 0.61803399f)))
            {
                rqGiVis.CommitNonOpaqueTriangleHit();
            }
        }
    }
    return (rqGiVis.CommittedStatus() == COMMITTED_TRIANGLE_HIT);
}

[numthreads(8, 8, 1)]
void CSRestirGiSpatialMain(uint3 dtid : SV_DispatchThreadID)
{
    const uint restirGiSlotBase = uint(max(uDxrAirLight.w, 0.0f) + 0.5f);
    if (restirGiSlotBase == 0u)
    {
        return;
    }
    const uint depthSlot = (uDepthSrvSlot != 0u) ? min(uDepthSrvSlot, 32767u) : 8201u;
    const uint thinSlot  = (uThinGBufSrvSlot != 0u) ? min(uThinGBufSrvSlot, 32767u) : 8202u;
    Texture2D<uint4>    tGiTemp    = ResourceDescriptorHeap[uSrvHeapFrameBase + restirGiSlotBase + 2u];
    RWTexture2D<uint4>  uGiHist    = ResourceDescriptorHeap[uSrvHeapFrameBase + restirGiSlotBase + 1u];
    RWTexture2D<uint>   uGiPrevGeo = ResourceDescriptorHeap[uSrvHeapFrameBase + restirGiSlotBase + 5u];
    RWTexture2D<float4> uDiffGiOut = ResourceDescriptorHeap[uSrvHeapFrameBase + 8221u];

    uint vpW = uViewportWidth;
    uint vpH = uViewportHeight;
    if (vpW == 0u || vpH == 0u) { uDiffGiOut.GetDimensions(vpW, vpH); }
    if (dtid.x >= vpW || dtid.y >= vpH || vpW == 0u || vpH == 0u) { return; }

    const bool splitDiffGiActive = ((uDxrRadCacheParams.z & 8u) != 0u);
    const bool rrBypassDiffModulate = splitDiffGiActive && ((uDxrRadCacheParams.z & 16u) != 0u);
    const RestirGiReservoir cRes = restirGiUnpackReservoir(tGiTemp.Load(int3(dtid.xy, 0)));
    float3 hitWorldPos, hitCamRel, worldN, viewDir, primaryAlbedo;
    float viewDist;
    bool isRigged, isRiggedCutout;
    if (cRes.M == 0u || !restirGiLoadPrimarySurface(
            dtid.xy, vpW, vpH, depthSlot, thinSlot, true, rrBypassDiffModulate,
            hitWorldPos, hitCamRel, worldN, viewDir, viewDist, isRigged, isRiggedCutout, primaryAlbedo))
    {
        uGiHist[dtid.xy] = uint4(0u, 0u, 0u, 0u);
        uGiPrevGeo[dtid.xy] = 0u;
        uDiffGiOut[dtid.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    // Store exact camera-origin Euclidean distance length(hitCamRel) so temporal reprojection
    // matches expectedPrevDist = length(hitCamRel - camDelta) identically at any nearZ or camera mode.
    const float centerCamDist = length(hitCamRel);
    uGiPrevGeo[dtid.xy] = restirPackGeoHint(centerCamDist, worldN);

    const bool reverseZ = ((uDxrFlags.x & 1u) != 0u);
    const uint rawMaxM = (uDxrRadCacheParams.z >> 11u) & 31u;
    const uint maxM = clamp(rawMaxM > 0u ? rawMaxM : 12u, 4u, 16u);
    const uint dxrAlphaCapBounceRaw = (uDxrFlags.x >> 24u) & 0xFFu;
    const uint maxVisSteps = min((dxrAlphaCapBounceRaw >= 4u) ? min(dxrAlphaCapBounceRaw, 24u) : 6u, 6u);
    const float maxShadowDist = (uDxrSunDirAndMaxDist.w > 0.1f) ? uDxrSunDirAndMaxDist.w : 256.0f;
    const float bounceMaxDist = min(maxShadowDist, 64.0f);

    float3 cDir;
    float cCos;
    const float cPdf = restirGiEvalSampleAtSurface(cRes, hitCamRel, worldN, cDir, cCos);
    const bool cHasCand = (cPdf > 1e-6f && cRes.W > 0.0f);

    // 1. Gather up to 3 valid spatial neighbors in an Owen-Sobol-rotated 120-deg stratified annulus
    // (cuts spatial unproject + reservoir gather + GRIS pairwise MIS math by 25% and increases
    // freshThisFrame visibility skips while retaining 4x12=48 spatiotemporal samples before 6-pass ReBLUR).
    uint rng = (dtid.x * 374761393u) ^ (dtid.y * 668265263u) ^ (uDxrFlags.w * 2246822519u) ^ 0x9E3779B1u;
    const float2 xiDisk = dxrSampleOwenSobol2D(dtid.xy, uDxrFlags.w, 20u);
    const float baseAngle = xiDisk.y * 6.2831853f;
    const float maxVpRad = clamp(float(min(vpW, vpH)) * 0.25f, 4.0f, 18.0f);
    const float maxRad = (cRes.M <= 2u) ? min(maxVpRad, 12.0f) : maxVpRad;
    const float minRad = min(3.0f, maxRad * 0.45f);

    Texture2D<float>  tDepthNb = ResourceDescriptorHeap[uSrvHeapFrameBase + depthSlot];
    Texture2D<float4> tThinNb  = ResourceDescriptorHeap[uSrvHeapFrameBase + thinSlot];
    const float cRawD = tDepthNb.Load(int3(dtid.xy, 0));

    RestirGiReservoir nbResList[3];
    float3 nbCamRels[3];
    float3 nbNormals[3];
    uint nbValidCount = 0u;

    [unroll]
    for (uint ni = 0u; ni < 3u; ++ni)
    {
        const float ang = baseAngle + float(ni) * 2.0943951f + (restirRand01(rng) - 0.5f) * 0.65f;
        const float ringT = (float(ni) + restirRand01(rng)) * (1.0f / 3.0f);
        const float rad = lerp(minRad, maxRad, ringT);
        float sA, cA;
        sincos(ang, sA, cA);
        const int2 nbPx = int2(dtid.xy) + int2(round(float2(cA, sA) * rad));
        if (nbPx.x < 0 || nbPx.y < 0 || nbPx.x >= int(vpW) || nbPx.y >= int(vpH) ||
            (nbPx.x == int(dtid.x) && nbPx.y == int(dtid.y)))
        {
            continue;
        }
        const float nbRawD = tDepthNb.Load(int3(nbPx, 0));
        if (reverseZ ? (nbRawD <= 1e-6f) : (nbRawD >= 0.999999f))
        {
            continue;
        }
        // Fast normal early-out BEFORE unprojectDxrPoint (4x4 mul), midpoint/quarter depth reads,
        // and tGiTemp.Load (16B): rejects perpendicular walls, corners, and silhouettes immediately.
        const float4 nbThin = tThinNb.Load(int3(nbPx, 0));
        float3 nbN = decodeOctahedralNormal(nbThin.rg);
        if (abs(dot(nbN, worldN)) < 0.72f)
        {
            continue;
        }
        const float2 nbUv = (float2(nbPx) + 0.5f) / float2(vpW, vpH);
        const float2 nbNdc = float2(nbUv.x * 2.0f - 1.0f, 1.0f - nbUv.y * 2.0f);
        const float3 nbWorld = unprojectDxrPoint(nbNdc, nbRawD);
        const float3 nbCamRel = nbWorld - uDxrCameraOriginAndRoughCut.xyz;
        const float nbDist = sqrt(max(dot(nbCamRel, nbCamRel), 1e-8f));
        const float3 nbViewDir = -nbCamRel / nbDist;
        float nbNv = dot(nbN, nbViewDir);
        if (nbNv < -0.50f) { nbN = -nbN; nbNv = -nbNv; }
        if (nbNv < 0.03f)
        {
            const float3 pn = nbN - nbViewDir * (nbNv - 0.03f);
            const float pl = dot(pn, pn);
            nbN = (pl > 1e-8f && isfinite(pl)) ? (pn * rsqrt(pl)) : nbViewDir;
        }
        const float spatNdotv = saturate(abs(dot(worldN, viewDir)));
        const float spatDistTol = max(centerCamDist * (0.08f + 0.25f * (1.0f - spatNdotv)), 0.12f);
        if (abs(nbDist - centerCamDist) > spatDistTol ||
            dot(nbN, worldN) < 0.80f ||
            abs(dot(nbCamRel - hitCamRel, worldN)) > max(centerCamDist * 0.04f, 0.08f))
        {
            continue;
        }
        // Midpoint (+ quarter-span on wide taps) depth guard: only fetch intermediate depth taps
        // after neighbor normal, distance, and coplanarity have already passed.
        const int2 midPx = (int2(dtid.xy) + nbPx) >> 1;
        const float midRawD = tDepthNb.Load(int3(midPx, 0));
        if (reverseZ ? (midRawD <= 1e-6f) : (midRawD >= 0.999999f))
        {
            continue;
        }
        if (rad > 11.0f)
        {
            const int2 q1Px = (int2(dtid.xy) + midPx) >> 1;
            const int2 q3Px = (midPx + nbPx) >> 1;
            const float q1RawD = tDepthNb.Load(int3(q1Px, 0));
            const float q3RawD = tDepthNb.Load(int3(q3Px, 0));
            if ((reverseZ ? (q1RawD <= 1e-6f || q3RawD <= 1e-6f) : (q1RawD >= 0.999999f || q3RawD >= 0.999999f)))
            {
                continue;
            }
        }
        if (reverseZ ? (midRawD > max(cRawD, nbRawD)) : (midRawD < min(cRawD, nbRawD)))
        {
            const float2 midUv = (float2(midPx) + 0.5f) / float2(vpW, vpH);
            const float2 midNdc = float2(midUv.x * 2.0f - 1.0f, 1.0f - midUv.y * 2.0f);
            const float3 midWorld = unprojectDxrPoint(midNdc, midRawD);
            const float midDist = length(midWorld - uDxrCameraOriginAndRoughCut.xyz);
            if (midDist < min(centerCamDist, nbDist) - max(centerCamDist * 0.04f, 0.08f))
            {
                continue;
            }
        }
        const RestirGiReservoir nbRes = restirGiUnpackReservoir(tGiTemp.Load(int3(nbPx, 0)));
        if (nbRes.M == 0u)
        {
            continue;
        }
        nbResList[nbValidCount] = nbRes;
        nbCamRels[nbValidCount] = nbCamRel;
        nbNormals[nbValidCount] = nbN;
        ++nbValidCount;
    }
)") + std::string(R"(
    // 2. Optimal GRIS Defensive Pairwise MIS (Lin et al. 2022 Alg. 6: cEffM = cRes.M / K gives equal 1/(K+1)
    // weights when M matches, ~36% lower variance than unscaled M_c) + symmetric solid-angle Jacobian +
    // unweighted darkSteps average.
    float darkSum = cRes.darkSteps * float(cRes.M);
    float darkWSum = float(cRes.M);

    float combWSum = 0.0f;
    float3 combRgbSum = float3(0.0f, 0.0f, 0.0f);
    float centerMisW = (nbValidCount == 0u) ? 1.0f : 0.0f;
    const float invK = (nbValidCount > 0u) ? rcp(float(nbValidCount)) : 1.0f;
    const float cEffM = float(cRes.M) * invK;

    RestirGiReservoir winRes = cRes;
    float winPdf = 0.0f;
    float winCos = 0.0f;
    float3 winDir = cDir;
    bool selectedFromNeighbor = false;

    for (uint vi = 0u; vi < nbValidCount; ++vi)
    {
        const RestirGiReservoir nbRes = nbResList[vi];
        const uint nbM = nbRes.M;
        darkSum += nbRes.darkSteps * float(nbM);
        darkWSum += float(nbM);

        if (nbRes.W > 0.0f)
        {
            float3 nbDirAtC, nbDirAtNb;
            float nbCosAtC, nbCosAtNb;
            const float nbPdfAtC = restirGiEvalSampleAtSurface(nbRes, hitCamRel, worldN, nbDirAtC, nbCosAtC);
            const float nbOwnPdf = restirGiEvalSampleAtSurface(nbRes, nbCamRels[vi], nbNormals[vi], nbDirAtNb, nbCosAtNb);
            const float jNbToC = (nbPdfAtC > 1e-6f && nbOwnPdf > 1e-6f)
                ? restirGiEvalJacobian(nbRes, nbCamRels[vi], nbNormals[vi], hitCamRel, worldN)
                : 0.0f;
            if (jNbToC > 0.0f)
            {
                const float pCenterInNbDom = nbPdfAtC * jNbToC;
                const float mNb = (float(nbM) * nbOwnPdf) /
                    max(cEffM * pCenterInNbDom + float(nbM) * nbOwnPdf, 1e-7f);
                const float effNbW = isRigged ? min(nbRes.W, isRiggedCutout ? 6.0f : 10.0f) : nbRes.W;
                const float wNb = invK * mNb * pCenterInNbDom * effNbW;
                combWSum += wNb;
                const float nbResLuma = dot(nbRes.radiance, float3(0.2126f, 0.7152f, 0.0722f));
                if (wNb > 0.0f && nbResLuma > 1e-6f)
                {
                    combRgbSum += nbRes.radiance * (wNb / nbResLuma);
                }
                if (wNb > 0.0f && restirRand01(rng) * combWSum < wNb)
                {
                    winRes = nbRes;
                    winPdf = nbPdfAtC;
                    winCos = nbCosAtC;
                    winDir = nbDirAtC;
                    selectedFromNeighbor = true;
                }
            }
        }

        if (cHasCand)
        {
            float3 cDirAtNb;
            float cCosAtNb;
            const float cPdfAtNb = restirGiEvalSampleAtSurface(cRes, nbCamRels[vi], nbNormals[vi], cDirAtNb, cCosAtNb);
            const float jCToNb = (cPdfAtNb > 1e-6f)
                ? restirGiEvalJacobian(cRes, hitCamRel, worldN, nbCamRels[vi], nbNormals[vi])
                : 0.0f;
            const float pNbInCenterDom = (jCToNb > 0.0f) ? (cPdfAtNb * jCToNb) : 0.0f;
            centerMisW += invK * (cEffM * cPdf) /
                max(cEffM * cPdf + float(nbM) * pNbInCenterDom, 1e-7f);
        }
    }

    if (cHasCand)
    {
        const float wC = centerMisW * cPdf * cRes.W;
        combWSum += wC;
        const float cResLuma = dot(cRes.radiance, float3(0.2126f, 0.7152f, 0.0722f));
        if (wC > 0.0f && cResLuma > 1e-6f)
        {
            combRgbSum += cRes.radiance * (wC / cResLuma);
        }
        if (wC > 0.0f && restirRand01(rng) * combWSum < wC)
        {
            winRes = cRes;
            winPdf = cPdf;
            winCos = cCos;
            winDir = cDir;
            selectedFromNeighbor = false;
        }
    }

    const float avgDarkSteps = clamp(darkSum / max(darkWSum, 1.0f), -4.0f, 20.0f);
    const float maxGiFinalW = isRiggedCutout ? 6.0f : (isRigged ? 10.0f : 256.0f);
    float finalW = (winPdf > 1e-6f && combWSum > 0.0f) ? min(combWSum / winPdf, maxGiFinalW) : 0.0f;
    // Propagate temporal history length cRes.M (NOT spatial sum cRes.M + sum(nbM), which would grow 5^k
    // across frames, collapse the time-based ramp in 2 frames, and break multi-frame slotChangedMask decay).
    const uint histM = clamp(cRes.M, 1u, maxM);

    // 3. Hardware Visibility Ray (1 RayQuery to selected secondary hit on temporal/spatial reuse)
    const float ndotv = saturate(dot(worldN, viewDir));
    const float rigCutVisBias = clamp(viewDist * 0.035f, 0.045f, 0.075f);
    const float rigCutVisTMin = clamp(viewDist * 0.025f, 0.030f, 0.050f);
    const float visBias = isRigged
        ? clamp((0.003f + 0.005f * (1.0f - ndotv)) * min(viewDist, 32.0f), isRiggedCutout ? rigCutVisBias : 0.045f, 0.085f)
        : clamp((0.0025f + 0.0045f * (1.0f - ndotv)) * min(viewDist, 48.0f), 0.018f, 0.12f);
    const float3 visOrig = hitWorldPos + worldN * visBias;
    const float visTMin = isRigged ? (isRiggedCutout ? rigCutVisTMin : 0.03f) : 0.005f;
    bool visOccluded = false;
    // Skip redundant visibility RayQuery when center won AND was freshly traced from this exact pixel this frame.
    if (finalW > 0.0f && winPdf > 1e-6f && (selectedFromNeighbor || (cRes.M > 1u && !cRes.freshThisFrame)))
    {
        if (restirGiTraceVisibilityOccluded(winRes, visOrig, visTMin, bounceMaxDist, maxVisSteps, dtid.xy, 21u))
        {
            visOccluded = true;
            finalW = 0.0f;
            winRes.radiance = float3(0.0f, 0.0f, 0.0f);
        }
    }

    // 4. Decoupled temporal-only history (Ouyang et al. ReSTIR GI): store temporal reservoir cRes
    // (NEVER spatially-cloned winRes) in uGiHist to prevent multi-frame spatial correlation blobs
    // across matte walls, while still zeroing occluded center history samples (W=0) on moving blockers/ceilings
    // without tracing a redundant second visibility ray when an unrelated neighbor sample was occluded.
    RestirGiReservoir histRes = cRes;
    histRes.M = histM;
    histRes.freshThisFrame = false;
    histRes.darkSteps = clamp(cRes.darkSteps, -4.0f, 20.0f);
    if (visOccluded && cHasCand)
    {
        if (!selectedFromNeighbor ||
            (!cRes.freshThisFrame &&
             restirGiTraceVisibilityOccluded(cRes, visOrig, visTMin, bounceMaxDist, maxVisSteps, dtid.xy, 22u)))
        {
            histRes.W = 0.0f;
            histRes.radiance = float3(0.0f, 0.0f, 0.0f);
        }
    }
    uGiHist[dtid.xy] = restirGiPackReservoir(histRes);

    // Preserve bit-exact unbiased luminance (0 when occluded, winLuma * winCos * finalW when visible)
    // while using the MIS-weighted chromaticity across center + valid coplanar spatial neighbors so
    // single-sample hue lock (blue sky vs warm floor vs green foliage) never freezes into colored wall clouds.
    const float targetGiLuma = (finalW > 0.0f && winCos > 0.0f)
        ? (dot(winRes.radiance, float3(0.2126f, 0.7152f, 0.0722f)) * (winCos * finalW))
        : 0.0f;
    const float combRgbLuma = dot(combRgbSum, float3(0.2126f, 0.7152f, 0.0722f));
    float3 giRgb = (targetGiLuma > 0.0f)
        ? ((combRgbLuma > 1e-6f)
            ? (combRgbSum * (targetGiLuma / combRgbLuma))
            : (winRes.radiance * (winCos * finalW)))
        : float3(0.0f, 0.0f, 0.0f);
    giRgb = float3(
        isfinite(giRgb.r) ? max(giRgb.r, 0.0f) : 0.0f,
        isfinite(giRgb.g) ? max(giRgb.g, 0.0f) : 0.0f,
        isfinite(giRgb.b) ? max(giRgb.b, 0.0f) : 0.0f);
    if (isRigged && ((uDxrRadCacheParams.z & 32u) != 0u))
    {
        // Match dxrTracePixelBody's outdoor avatar sky-fill when spatial visibility self-occludes
        // against stacked hair strands/buns; indoors dxrSkyOpenAbove drops to 0 so rooms stay dark.
        const uint rigSpSamplerBank = min(uSrvHeapFrameBase >> 15u, 2u) * 16u;
        SamplerState sRigSpClamp = SamplerDescriptorHeap[rigSpSamplerBank + 8u];
        giRgb = dxrAvatarFillLight(giRgb, visOrig, worldN, visOccluded, sRigSpClamp);
    }
    const float giLuma = dot(giRgb, float3(0.2126f, 0.7152f, 0.0722f));
    const float maxGiLuma = (isRiggedCutout && cRes.M <= 2u)
        ? 1.6f
        : (isRiggedCutout ? 2.4f : ((isRigged && cRes.M <= 2u) ? 2.5f : (isRigged ? 3.8f : 12.0f)));
    if (giLuma > maxGiLuma)
    {
        giRgb *= (maxGiLuma / giLuma);
    }

    float4 diffGiOut = float4(
        rrBypassDiffModulate ? (primaryAlbedo * giRgb) : giRgb,
        firedodoAlphaOfDarkSteps(avgDarkSteps));
    if (rrBypassDiffModulate && diffGiOut.a > 0.0f)
    {
        diffGiOut = dxrApplyRrBypassRoomLight(diffGiOut, hitWorldPos, worldN, primaryAlbedo);
    }
    uDiffGiOut[dtid.xy] = diffGiOut;
}
)") + std::string(R"(
// ============================================================================
// Wildfire R155 (Path Tracing Steg 4): World-Space Radiance Cache Resolve,
// Temporal EMA Smoothing, Reset, and Staleness Eviction Pass.
// ============================================================================
[numthreads(256, 1, 1)]
void CSDxrRadCacheResolveMain(uint3 dtid : SV_DispatchThreadID)
{
    const uint cap = uDxrRadCacheParams.x;
    const uint idx = dtid.x;
    if (idx >= cap)
    {
        return;
    }
    RWStructuredBuffer<uint4>  gKeys     = ResourceDescriptorHeap[uSrvHeapFrameBase + 8248u];
    RWStructuredBuffer<uint4>  gAccum    = ResourceDescriptorHeap[uSrvHeapFrameBase + 8249u];
    RWStructuredBuffer<float4> gResolved = ResourceDescriptorHeap[uSrvHeapFrameBase + 8251u];

    if (uDxrMultiBounceParams.z > 0.5f)
    {
        gKeys[idx] = uint4(0u, 0u, 0u, 0u);
        gAccum[idx] = uint4(0u, 0u, 0u, 0u);
        gResolved[idx] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    const uint4 acc = gAccum[idx];
    const uint frameIdx = uDxrRadCacheParams.w;
    const uint maxAge = max(uDxrRadCacheParams.y, 4u);
    if (acc.w > 0u)
    {
        gAccum[idx] = uint4(0u, 0u, 0u, 0u);
        const float invScale = rcp(float(acc.w) * 1024.0f);
        const float3 frameMean = clamp(float3(acc.xyz) * invScale, float3(0.0f, 0.0f, 0.0f), float3(6.0f, 6.0f, 6.0f));
        const float4 prev = gResolved[idx];
        const float prevW = (all(isfinite(prev)) && prev.a > 0.0f) ? prev.a : 0.0f;
        const float alphaFloor = lerp(0.10f, 0.25f, saturate(float(acc.w) * (1.0f / 8.0f)));
        const float alpha = max(rcp(prevW + 1.0f), alphaFloor);
        const float3 smoothed = (prevW > 0.01f) ? lerp(max(prev.rgb, 0.0f), frameMean, alpha) : frameMean;
        gResolved[idx] = float4(min(smoothed, float3(6.0f, 6.0f, 6.0f)), min(prevW + 1.0f, 32.0f));
        gKeys[idx].z = frameIdx;
    }
    else
    {
        const uint4 k = gKeys[idx];
        if (k.x != 0u)
        {
            const uint age = frameIdx - k.z;
            if (age > maxAge)
            {
                gKeys[idx] = uint4(0u, 0u, 0u, 0u);
                gAccum[idx] = uint4(0u, 0u, 0u, 0u);
                gResolved[idx] = float4(0.0f, 0.0f, 0.0f, 0.0f);
            }
        }
    }
}
#endif
)") + std::string(R"(
#ifndef FIREDODO_DXR_ENABLE_SER
// ============================================================================
// Alternativ A: Half-Resolution Hardware DXR Water Reflection Trace
// Runs post-Stage-1 inside dispatchRayTracing (zero Stage 1 split, preserves allowDxrUiOverlap).
// Uses deterministic 0.50 alpha cutoff so boats/piers/trees reflected on water never strobe.
// ============================================================================
[numthreads(8, 8, 1)]
void CSDxrWaterReflMain(uint3 dtid : SV_DispatchThreadID)
{
    uint vpW = uViewportWidth;
    uint vpH = uViewportHeight;
    if (vpW == 0u || vpH == 0u)
    {
        return;
    }
    const uint halfW = (vpW + 1u) / 2u;
    const uint halfH = (vpH + 1u) / 2u;
    if (dtid.x >= halfW || dtid.y >= halfH)
    {
        return;
    }

    Texture2D<float4> tWaterSurf = ResourceDescriptorHeap[uSrvHeapFrameBase + 8194u];
    RWTexture2D<float4> uWaterHalfOut = ResourceDescriptorHeap[uSrvHeapFrameBase + 8195u];

    float4 bestSurf = float4(0.0f, 0.0f, 0.0f, 0.0f);
    uint2 bestPx = uint2(0u, 0u);
    bool foundWater = false;
    [unroll]
    for (uint oy = 0u; oy < 2u; ++oy)
    {
        [unroll]
        for (uint ox = 0u; ox < 2u; ++ox)
        {
            const uint2 px = min(dtid.xy * 2u + uint2(ox, oy), uint2(vpW - 1u, vpH - 1u));
            const float4 s = tWaterSurf.Load(int3(px, 0));
            if (s.a > 0.0f && s.b > 0.01f && all(isfinite(s)))
            {
                if (!foundWater || s.b > bestSurf.b + 0.01f || (abs(s.b - bestSurf.b) <= 0.01f && s.a < bestSurf.a))
                {
                    foundWater = true;
                    bestSurf = s;
                    bestPx = px;
                }
            }
        }
    }
    if (!foundWater)
    {
        uWaterHalfOut[dtid.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    const bool reverseZ = ((uDxrFlags.x & 1u) != 0u);
    const float2 uv = (float2(bestPx) + 0.5f) / float2(vpW, vpH);
    const float2 ndcXy = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    const float3 nearWorldPos = unprojectDxrPoint(ndcXy, reverseZ ? 1.0f : 0.0f);
    const float3 midWorldPos = unprojectDxrPoint(ndcXy, 0.5f);
    const float3 rayVec = midWorldPos - nearWorldPos;
    const float rayLenSq = dot(rayVec, rayVec);
    if (rayLenSq <= 1e-10f || !isfinite(rayLenSq))
    {
        uWaterHalfOut[dtid.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }
    const float3 incidentDir = rayVec * rsqrt(rayLenSq);
    const float waterDist = clamp(bestSurf.a, 0.05f, 512.0f);
    float3 waterN = decodeOctahedralNormal(bestSurf.rg);
    if (waterN.z < 0.05f)
    {
        waterN.z = 0.05f;
        waterN = normalize(waterN);
    }
    float3 reflDir = reflect(incidentDir, waterN);
    if (reflDir.z < 0.0f)
    {
        reflDir.z = abs(reflDir.z) * 0.25f + 0.01f;
    }
    reflDir = normalize(reflDir);

    const float maxShadowDist = (uDxrSunDirAndMaxDist.w > 0.1f) ? uDxrSunDirAndMaxDist.w : 256.0f;
    const float wMaxDist = min(maxShadowDist, 192.0f);
    const uint dxrAlphaCapPrimaryRaw = (uDxrFlags.x >> 8u) & 0xFFu;
    const uint maxReflSteps = (dxrAlphaCapPrimaryRaw >= 6u) ? min(dxrAlphaCapPrimaryRaw, 48u) : 12u;

    RayDesc wRay;
    wRay.Origin = uDxrCameraOriginAndRoughCut.xyz + incidentDir * waterDist + waterN * 0.05f;
    wRay.Direction = reflDir;
    wRay.TMin = 0.04f;
    wRay.TMax = wMaxDist;

    uint hitInstId = 0u;
    uint hitPrimIdx = 0u;
    float hitT = wMaxDist;
    float2 hitBary = float2(0.0f, 0.0f);
    float3x4 hitO2W = (float3x4)0;
    if (!dxrTraceShadedHit(
            wRay,
            RAY_FLAG_NONE,
            0x01u,
            maxReflSteps,
            0.5f,
            hitInstId,
            hitPrimIdx,
            hitT,
            hitBary,
            hitO2W))
    {
        uWaterHalfOut[dtid.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    const float3 hitPos = wRay.Origin + reflDir * hitT;
    float3 hitN = float3(0.0f, 0.0f, 1.0f);
    float hitRough = 0.5f;
    float hitOrmMetal = 1.0f;
    float3 hitEmTexRgb = float3(1.0f, 1.0f, 1.0f);
    const float primFoot = (2.0f / max(float(vpH), 360.0f)) * max(waterDist, 0.25f);
    const float coneW = primFoot + hitT * 0.015f;
    const float mipLod = clamp(log2(max(1.0f, coneW * 20.0f)), 0.0f, 5.0f);
    const float4 hitAlb = sampleDxrHitAlbedoAndNormal(
        hitInstId, hitPrimIdx, hitBary, hitO2W, mipLod,
        hitN, hitRough, hitOrmMetal, hitEmTexRgb);
    if (dot(hitN, reflDir) > 0.0f)
    {
        hitN = -hitN;
    }

    float3 sunDir = uDxrSunDirAndMaxDist.xyz;
    const float sunLenSq = dot(sunDir, sunDir);
    sunDir = (sunLenSq > 1e-8f) ? (sunDir * rsqrt(sunLenSq)) : float3(0.0f, 0.0f, 1.0f);
    const uint dxrSamplerBankBase = min(uSrvHeapFrameBase >> 15u, 2u) * 16u;
    SamplerState sClamp = SamplerDescriptorHeap[dxrSamplerBankBase + 8u];
    float3 shaded = dxrShadeReflectedSurface(
        hitInstId,
        hitPrimIdx,
        hitPos,
        hitN,
        wRay.Origin,
        max(0.02f, 0.003f * hitT),
        hitAlb.rgb,
        hitOrmMetal,
        hitEmTexRgb,
        sunDir,
        maxShadowDist,
        12u,
        bestPx,
        11u,
        false,
        sClamp);
    const float shLuma = dot(shaded, float3(0.2126f, 0.7152f, 0.0722f));
    if (shLuma > 12.0f)
    {
        shaded *= (12.0f / shLuma);
    }
    const float hitFade = 1.0f - smoothstep(wMaxDist * 0.72f, wMaxDist, hitT);
    uWaterHalfOut[dtid.xy] = float4(all(isfinite(shaded)) ? max(shaded, 0.0f) : float3(0.0f, 0.0f, 0.0f), hitFade);
}
#endif
)") + firedodo_dxr_air_light::firedodoGetDxrAirLightHlsl();
    return kBindlessDxrRaytracingHlsl.c_str();
}

const char* firedodoGetDxrHdrReflectionCompositeHlsl() noexcept
{
    static const std::string kDxrHdrReflectionCompositeHlsl = std::string(R"(
Texture2D<float4> tDxrRefl : register(t0);
Texture2D<float4> tThinGBuf : register(t1);
Texture2D<float>  tAlphaOverlayMask : register(t2);
Texture2D<float4> tRestirDi : register(t3);
Texture2D<float4> tDxrDiffGi : register(t4);
Texture2D<uint>   tAlphaOptDepth : register(t5);
Texture2D<float4> tRasterDiffAmb : register(t6);
Texture2D<float4> tRasterSpecIbl : register(t7);
Texture2D<float4> tWaterRtHalf : register(t8);
Texture2D<float4> tWaterRtSurf : register(t9);
Texture2D<float4> tWaterRtPrevRefl : register(t10);
cbuffer DxrCompositeCB : register(b0)
{
    uint4 uCompConsts; // x: flags (1=ptReplaceIndirect, 2=hasOptDepth, 4=hasRasterSplit, 8=rawDiffGi, 16=hasWaterRt), bits 16..23=minDiffRatioQ8, 24..31=roomLightQ8, y: w, z: h, w: hasDiffGi
    float uCompRoomEnough; // the ambient light that is enough for the room light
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

float4 VSDxrHdrCompositeFullScreen(uint vid : SV_VertexID) : SV_Position
{
    float2 uv = float2((vid << 1u) & 2u, vid & 2u);
    return float4(uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f), 0.0f, 1.0f);
}

float4 PSDxrHdrComposite(float4 pos : SV_Position) : SV_Target0
{
    const int2 center = int2(pos.xy);
    const bool ptReplaceIndirect = ((uCompConsts.x & 1u) != 0u);
    const bool hasOptDepth = ((uCompConsts.x & 2u) != 0u);
    const bool hasRasterSplit = ((uCompConsts.x & 4u) != 0u);
    const bool isRawDiffGi = ((uCompConsts.x & 8u) != 0u);
    const bool hasWaterRt = ((uCompConsts.x & 16u) != 0u);
    const uint minDiffRatioQ8 = (uCompConsts.x >> 16u) & 0xFFu;
    const float minDiffRatio = (minDiffRatioQ8 > 0u) ? (float(minDiffRatioQ8) * (1.0f / 255.0f)) : 0.20f;
    const bool hasDiffGiTex = (uCompConsts.w != 0u);

    // Alternativ A: Joint-upsampled half-res DXR water reflection exact delta (rtRefl - prevRefl) * wRefl.
    // Evaluated BEFORE optical-depth transmittance discard so water pixels replace SSR/env cleanly
    // while keeping seabed DXR deltas suppressed underneath.
    float3 waterRtDelta = float3(0.0f, 0.0f, 0.0f);
    bool hasWaterRtDelta = false;
    if (hasWaterRt)
    {
        const float4 wSurf = tWaterRtSurf.Load(int3(center, 0));
        if (wSurf.a > 0.0f && wSurf.b > 0.01f && all(isfinite(wSurf)))
        {
            const float fullDist = wSurf.a;
            const float wRefl = saturate(wSurf.b);
            const int2 halfMax = int2(max((int(uCompConsts.y) + 1) / 2 - 1, 0), max((int(uCompConsts.z) + 1) / 2 - 1, 0));
            const int2 fullMax = int2(max(int(uCompConsts.y) - 1, 0), max(int(uCompConsts.z) - 1, 0));
            const int2 baseH = center / 2;
            const float2 fracH = (float2(center) + 0.5f) * 0.5f - (float2(baseH) + 0.5f);
            const int2 off0 = int2(fracH.x >= 0.0f ? 1 : -1, fracH.y >= 0.0f ? 1 : -1);
            const float wx1 = abs(fracH.x);
            const float wy1 = abs(fracH.y);
            float3 rtSum = float3(0.0f, 0.0f, 0.0f);
            float fadeSum = 0.0f;
            float wSum = 0.0f;
            const float distSigma = max(0.45f, fullDist * 0.05f);
            [unroll]
            for (uint ti = 0u; ti < 4u; ++ti)
            {
                const int2 hOff = int2((ti & 1u) != 0u ? off0.x : 0, (ti & 2u) != 0u ? off0.y : 0);
                const int2 hC = clamp(baseH + hOff, int2(0, 0), halfMax);
                const float bilinearW = (((ti & 1u) != 0u) ? wx1 : (1.0f - wx1)) * (((ti & 2u) != 0u) ? wy1 : (1.0f - wy1));
                const float4 hSample = tWaterRtHalf.Load(int3(hC, 0));
                const float4 hSurf = tWaterRtSurf.Load(int3(clamp(hC * 2, int2(0, 0), fullMax), 0));
                const float distW = (hSurf.a > 0.0f) ? exp(-abs(hSurf.a - fullDist) / distSigma) : 0.25f;
                const float w = bilinearW * distW;
                if (w > 1e-5f && all(isfinite(hSample)))
                {
                    if (hSample.a > 0.001f)
                    {
                        rtSum += max(hSample.rgb, 0.0f) * (w * hSample.a);
                        fadeSum += w * hSample.a;
                    }
                    wSum += w;
                }
            }
            if (fadeSum > 0.001f && wSum > 1e-5f)
            {
                const float3 rtRefl = rtSum / fadeSum;
                const float hitFade = saturate(fadeSum / wSum);
                const float3 prevRefl = max(tWaterRtPrevRefl.Load(int3(center, 0)).rgb, 0.0f);
                if (all(isfinite(rtRefl)) && all(isfinite(prevRefl)))
                {
                    waterRtDelta = (rtRefl - prevRefl) * (wRefl * hitFade);
                    hasWaterRtDelta = true;
                }
            }
        }
    }

    const float4 refl = tDxrRefl.Load(int3(center, 0));
    const float4 restirRaw = tRestirDi.Load(int3(center, 0));
    const float4 diffGiRaw = hasDiffGiTex ? tDxrDiffGi.Load(int3(center, 0)) : float4(0.0f, 0.0f, 0.0f, 0.0f);
    const bool reflFinite = all(isfinite(refl));
    const float3 restirRgb = (all(isfinite(restirRaw)) && restirRaw.a > 0.5f)
        ? max(restirRaw.rgb, float3(0.0f, 0.0f, 0.0f))
        : float3(0.0f, 0.0f, 0.0f);
    const bool hasRestir = dot(restirRgb, float3(1.0f, 1.0f, 1.0f)) > 1e-6f;
    const bool hasSplitDiffGi = hasDiffGiTex && all(isfinite(diffGiRaw)) && (diffGiRaw.a > 0.01f);
    const float3 splitDiffRgb = hasSplitDiffGi
        ? max(diffGiRaw.rgb, float3(0.0f, 0.0f, 0.0f))
        : float3(0.0f, 0.0f, 0.0f);
    const bool hasSplitDiffEnergy = dot(splitDiffRgb, float3(1.0f, 1.0f, 1.0f)) > 1e-6f;
    if (!reflFinite && !hasRestir && !hasSplitDiffGi && !hasSplitDiffEnergy && !hasWaterRtDelta)
    {
        discard;
    }

    // Phase 2 (F7): Exact physical transmittance from unified log-domain optical depth buffer
    // (fallback to TAA reactive mask only if optical depth is unavailable).
    float transmittance = 1.0f;
    if (hasOptDepth)
    {
        const uint tauQ = tAlphaOptDepth.Load(int3(center, 0));
        transmittance = (tauQ > 0u) ? exp(-float(tauQ) * (1.0f / 4096.0f)) : 1.0f;
    }
    else
    {
        transmittance = saturate(1.0f - saturate(tAlphaOverlayMask.Load(int3(center, 0))));
    }
    if (transmittance <= 0.005f)
    {
        if (hasWaterRtDelta)
        {
            return float4(waterRtDelta, 0.0f);
        }
        discard;
    }

    const float4 safeRefl = reflFinite ? refl : float4(0.0f, 0.0f, 0.0f, 0.0f);
    float3 effRestirRgb = restirRgb;
    if (isRawDiffGi && hasRestir)
    {
        // 3x3 8-neighbor firefly clamp on raw 1-spp ReSTIR DI when RR bypass skips CSRestirDiDenoiseMain.
        const int2 maxCR = int2(int(uCompConsts.y) - 1, int(uCompConsts.z) - 1);
        const float3 lwR = float3(0.2126f, 0.7152f, 0.0722f);
        float sumRL = 0.0f;
        float sumRL2 = 0.0f;
        float maxNbRL = 0.0f;
        float minNbRL = 1e6f;
        uint validRNb = 0u;
        [unroll]
        for (int rdy = -1; rdy <= 1; ++rdy)
        {
            [unroll]
            for (int rdx = -1; rdx <= 1; ++rdx)
            {
                if (rdx == 0 && rdy == 0) continue;
                const float4 rnb = tRestirDi.Load(int3(clamp(center + int2(rdx, rdy), int2(0, 0), maxCR), 0));
                if (all(isfinite(rnb)) && rnb.a > 0.5f)
                {
                    const float rl = dot(max(rnb.rgb, 0.0f), lwR);
                    sumRL += rl;
                    sumRL2 += rl * rl;
                    maxNbRL = max(maxNbRL, rl);
                    minNbRL = min(minNbRL, rl);
                    ++validRNb;
                }
            }
        }
        if (validRNb >= 2u)
        {
            const float invRN = rcp(float(validRNb));
            const float meanRL = sumRL * invRN;
            const float stdRL = sqrt(max(sumRL2 * invRN - meanRL * meanRL, 0.0f));
            const float curRL = dot(effRestirRgb, lwR);
            const float maxRL = (validRNb >= 4u)
                ? max(min(meanRL + 1.45f * stdRL + 0.008f, maxNbRL * 1.15f + 0.02f), minNbRL)
                : (meanRL + 2.0f * stdRL + 0.10f);
            if (curRL > maxRL && curRL > 1e-5f)
            {
                effRestirRgb *= (maxRL / curRL);
            }
        }
        else
        {
            const float curRL = dot(effRestirRgb, lwR);
            if (curRL > 1.5f)
            {
                effRestirRgb *= (1.5f / curRL);
            }
        }
    }
)") + std::string(R"(
    if (ptReplaceIndirect)
    {
        // Phase 2 (F1): Per-pixel independent diffuse GI & specular IBL replacement via signed additive HDR delta.
        // Untraced pixels (sky, mirrors, rough specular) keep exact raster indirect terms (delta = 0).
        float3 deltaDiff = float3(0.0f, 0.0f, 0.0f);
        float ambientKept = 1.0f;
        if (hasSplitDiffGi)
        {
            float3 rtDiff = min(splitDiffRgb, float3(3.5f, 3.5f, 3.5f));
            if (isRawDiffGi)
            {
                // 3x3 8-neighbor mean + 1.5*sigma firefly clamp rejects isolated raw 1-spp bounce spikes
                // (e.g. bright pink/orange bounce fireflies on dark couches & shadows when RR bypass is on)
                // while preserving genuine multi-pixel shadow edges and bounced light patches.
                const int2 maxC = int2(int(uCompConsts.y) - 1, int(uCompConsts.z) - 1);
                const float3 lw = float3(0.2126f, 0.7152f, 0.0722f);
                float sumL = 0.0f;
                float sumL2 = 0.0f;
                float maxNbL = 0.0f;
                float minNbL = 1e6f;
                uint validNb = 0u;
                [unroll]
                for (int dy = -1; dy <= 1; ++dy)
                {
                    [unroll]
                    for (int dx = -1; dx <= 1; ++dx)
                    {
                        if (dx == 0 && dy == 0) continue;
                        const float4 nb = tDxrDiffGi.Load(int3(clamp(center + int2(dx, dy), int2(0, 0), maxC), 0));
                        if (nb.a > 0.01f && all(isfinite(nb.rgb)))
                        {
                            const float nl = dot(max(nb.rgb, 0.0f), lw);
                            sumL += nl;
                            sumL2 += nl * nl;
                            maxNbL = max(maxNbL, nl);
                            minNbL = min(minNbL, nl);
                            ++validNb;
                        }
                    }
                }
                if (validNb >= 2u)
                {
                    const float invN = rcp(float(validNb));
                    const float meanL = sumL * invN;
                    const float stdL = sqrt(max(sumL2 * invN - meanL * meanL, 0.0f));
                    const float rtLuma = dot(rtDiff, lw);
                    const float maxAllowed = (validNb >= 4u)
                        ? max(min(meanL + 1.5f * stdL + 0.003f, maxNbL * 1.15f + 0.004f), minNbL)
                        : (meanL + 2.0f * stdL + 0.08f);
                    if (rtLuma > maxAllowed && rtLuma > 1e-5f)
                    {
                        rtDiff *= (maxAllowed / rtLuma);
                    }
                }
                else
                {
                    const float rtLuma = dot(rtDiff, lw);
                    if (rtLuma > 1.5f)
                    {
                        rtDiff *= (1.5f / rtLuma);
                    }
                }
            }
            const float4 rasterDiffSample = hasRasterSplit
                ? tRasterDiffAmb.Load(int3(center, 0))
                : float4(0.0f, 0.0f, 0.0f, 0.0f);
            // I15: Honor split validity (.a > 0.5) so unlit fullbright, jelly-doll, underwater, and
            // impostor pixels (which never wrote split targets) do not get RT GI double-added on top.
            if (!hasRasterSplit || rasterDiffSample.a > 0.5f)
            {
                const float3 rasterDiff = max(rasterDiffSample.rgb, float3(0.0f, 0.0f, 0.0f));
                const bool isRiggedSplitPx = (rasterDiffSample.a > 1.5f);
                rtDiff = firedodoRoomLight(
                    rtDiff, rasterDiff, firedodoAroundOfAlpha(diffGiRaw.a), float(uCompConsts.x >> 24u) * (1.0f / 255.0f),
                    firedodoRoomLightCounted(firedodoLumaOfAlpha(rasterDiffSample.a), uCompRoomEnough));
                if (isRiggedSplitPx)
                {
                    // Daytime outdoor sky/pergola fill is already ray-traced via rqRigSky in dxrTracePixelBody;
                    // keep the composite floor daytime-gated and modest so dark night/skybox clubs never lose
                    // PT shadow depth on avatars while daytime snow/overcast shadows still avoid black crush.
                    const float rigDayT = saturate((minDiffRatio - 0.165f) * (1.0f / 0.085f));
                    const float rigFloorFactor = lerp(minDiffRatio, max(minDiffRatio, 0.38f), rigDayT);
                    const float3 rigFloorRgb = rasterDiff * rigFloorFactor;
                    const float3 lwRig = float3(0.2126f, 0.7152f, 0.0722f);
                    const float rtL = dot(rtDiff, lwRig);
                    const float flL = dot(rigFloorRgb, lwRig);
                    const float3 clampedRigDiff = (rtL < flL)
                        ? lerp(rigFloorRgb, rtDiff, saturate(rtL / max(flL, 1e-4f)) * 0.35f)
                        : max(rtDiff, rigFloorRgb * 0.88f);
                    deltaDiff = clampedRigDiff - rasterDiff;
                }
                else
                {
                    // Daylight-aware multi-bounce ambient floor (0.20 night/clubs, 0.52 full sun) matching
                    // lit_classic.cpp overlayIndirectOcc so foliage canopies stay natural and alpha-blend
                    // terrain/sand overlays match opaque shadows seamlessly across polygon edges.
                    deltaDiff = max(rtDiff, rasterDiff * minDiffRatio) - rasterDiff;
                }
                const float3 lwAmb = float3(0.2126f, 0.7152f, 0.0722f);
                // A surface that scatters no light says nothing about how dark it is here.
                const float rasterLuma = dot(rasterDiff, lwAmb);
                ambientKept = (rasterLuma > 1e-6f) ? saturate(dot(rasterDiff + deltaDiff, lwAmb) / rasterLuma) : 1.0f;
            }
        }
        float3 deltaSpec = float3(0.0f, 0.0f, 0.0f);
        const float4 rasterSpecSample = hasRasterSplit
            ? tRasterSpecIbl.Load(int3(center, 0))
            : float4(0.0f, 0.0f, 0.0f, 0.0f);
        // Alpha in (2.5..3.5] encodes continuous hair specular protection weight (hairProtectW in (0..1]):
        // smoothly blend out isotropic 1.5cm self-hit reflection rays across hair coherence transitions,
        // and feather pure-dielectric RT reflections smoothly across [0.09..0.18] up to effRoughCut so
        // roughness maps / Specular AA straddling 0.18 never carve 1-pixel etched dark streaks.
        const float4 thinComp = tThinGBuf.Load(int3(center, 0));
        const float compRough = saturate(thinComp.b);
        const float compMetal = saturate(thinComp.a);
        const float hairProtectW = hasRasterSplit ? saturate(rasterSpecSample.a - 2.5f) : 0.0f;
        const float skinFuzzShare = (hasRasterSplit && rasterSpecSample.a > 2.0f && rasterSpecSample.a <= 2.5001f)
            ? saturate((rasterSpecSample.a - 2.0f) * 2.0f)
            : 0.0f;
        const float specAmbientKept = lerp(ambientKept, lerp(ambientKept, sqrt(ambientKept), 0.40f), hairProtectW);
        const bool isDielectricCutComp = (safeRefl.a >= 0.0f) && (compMetal < 0.20f);
        const float dielCutFeather = isDielectricCutComp
            ? (1.0f - smoothstep(0.09f, 0.18f, compRough))
            : 1.0f;
        const bool reflValid = (safeRefl.a < 0.0f) || (safeRefl.a >= 0.005f);
        const float rtSpecBlend = reflValid ? saturate(dielCutFeather * (1.0f - hairProtectW)) : 0.0f;
        if (rtSpecBlend > 1e-4f)
        {
            float3 rtSpec = max(safeRefl.rgb, float3(0.0f, 0.0f, 0.0f));
            const bool isRiggedSpecComp = hasRasterSplit && (tRasterDiffAmb.Load(int3(center, 0)).a > 1.5f);
            // Under RR hand-denoise bypass, clamp raw 1-spp specular fireflies across all glossy/rough surfaces
            // (not only avatars), leaving crisp mirror-smooth surfaces (compRough <= 0.06 or negative alpha) untouched.
            if ((isRiggedSpecComp || (isRawDiffGi && compRough > 0.06f)) && safeRefl.a > 0.0f)
            {
                const int2 maxCS = int2(int(uCompConsts.y) - 1, int(uCompConsts.z) - 1);
                const float3 lwS = float3(0.2126f, 0.7152f, 0.0722f);
                float sumSL = 0.0f, sumSL2 = 0.0f;
                uint validSNb = 0u;
                [unroll]
                for (int sdy = -1; sdy <= 1; ++sdy)
                {
                    [unroll]
                    for (int sdx = -1; sdx <= 1; ++sdx)
                    {
                        if (sdx == 0 && sdy == 0) continue;
                        const float4 snb = tDxrRefl.Load(int3(clamp(center + int2(sdx, sdy), int2(0, 0), maxCS), 0));
                        if (all(isfinite(snb)) && snb.a >= 0.005f)
                        {
                            const float sl = dot(max(snb.rgb, 0.0f), lwS);
                            sumSL += sl;
                            sumSL2 += sl * sl;
                            ++validSNb;
                        }
                    }
                }
                const float curSL = dot(rtSpec, lwS);
                const float maxSL = (validSNb >= 2u)
                    ? ((sumSL / float(validSNb)) + 1.5f * sqrt(max((sumSL2 / float(validSNb)) - (sumSL / float(validSNb)) * (sumSL / float(validSNb)), 0.0f)) + 0.04f)
                    : 0.75f;
                if (curSL > maxSL && curSL > 1e-5f)
                {
                    rtSpec *= (maxSL / curSL);
                }
            }
            if (!hasRasterSplit)
            {
                deltaSpec = rtSpec * rtSpecBlend;
            }
            else if (rasterSpecSample.a > 0.5f)
            {
                const float3 rasterSpecRgb = max(rasterSpecSample.rgb, float3(0.0f, 0.0f, 0.0f));
                const float3 fallbackSpecRgb = rasterSpecRgb * specAmbientKept;
                deltaSpec = lerp(fallbackSpecRgb, rtSpec, rtSpecBlend) - rasterSpecRgb;
                deltaSpec += rasterSpecRgb * (skinFuzzShare * specAmbientKept * rtSpecBlend);
            }
            else if (safeRefl.a < 0.0f || safeRefl.a >= 0.50f)
            {
                // Transparent mirror-glass receiver over sky/unsplit background still receives mirror reflection
                // (smooth mirrors encode positive reflWeight ~0.98 as well as negative tiny weights).
                deltaSpec = rtSpec;
            }
        }
        else if (hasRasterSplit && specAmbientKept < 1.0f)
        {
            // Probe light that no reflection ray replaces: the sheen of skin (alpha 2), anisotropic hair
            // (alpha 2.5..3.5), and rougher surfaces. Dim it with the traced ambient light so dark rooms stay
            // dark while outdoor hair keeps coherent silky sky sheen across opaque, alpha-mask, and PPLL cards.
            if (rasterSpecSample.a > 0.5f)
            {
                deltaSpec = max(rasterSpecSample.rgb, float3(0.0f, 0.0f, 0.0f)) * (specAmbientKept - 1.0f);
            }
        }
        const float3 outDelta = (deltaDiff + deltaSpec + effRestirRgb) * transmittance + waterRtDelta;
        return float4(outDelta, 0.0f);
    }

    // I2: Unified composite model for Hybrid (Tier 1) and bounce-off PT: when raster split targets are
    // valid, replace specular IBL via exact signed delta (rtSpec - rasterSpec) just like PT tiers so
    // mirrors/chrome never double-reflect and Auto tier transitions have zero specular brightness jump.
    // Keep specular and packed-bounce alpha bands strictly disjoint (0.005 when split GI tex is bound,
    // 0.05 in legacy packed single-buffer mode) so shiny dielectric PBR floors are never double-counted.
    const float hybReflCut = hasDiffGiTex ? 0.005f : 0.05f;
    float3 deltaSpecHyb = float3(0.0f, 0.0f, 0.0f);
    if (hasRasterSplit)
    {
        const bool reflValidHyb = (safeRefl.a < 0.0f) || (safeRefl.a >= hybReflCut);
        if (reflValidHyb)
        {
            const float3 rtSpecHyb = max(safeRefl.rgb, float3(0.0f, 0.0f, 0.0f));
            const float4 rasterSpecSampleHyb = tRasterSpecIbl.Load(int3(center, 0));
            const float4 thinCompHyb = tThinGBuf.Load(int3(center, 0));
            const float hairProtectHyb = saturate(rasterSpecSampleHyb.a - 2.5f);
            const bool isDielCutHyb = (safeRefl.a >= 0.0f) && (saturate(thinCompHyb.a) < 0.20f);
            const float dielFeatherHyb = isDielCutHyb
                ? (1.0f - smoothstep(0.09f, 0.18f, saturate(thinCompHyb.b)))
                : 1.0f;
            const float rtSpecBlendHyb = saturate(dielFeatherHyb * (1.0f - hairProtectHyb));
            if (rasterSpecSampleHyb.a > 0.5f && rtSpecBlendHyb > 1e-4f)
            {
                const float skinFuzzShareHyb = (rasterSpecSampleHyb.a > 2.0f && rasterSpecSampleHyb.a <= 2.5001f)
                    ? saturate((rasterSpecSampleHyb.a - 2.0f) * 2.0f)
                    : 0.0f;
                deltaSpecHyb = (rtSpecHyb - max(rasterSpecSampleHyb.rgb, float3(0.0f, 0.0f, 0.0f))) * rtSpecBlendHyb;
                deltaSpecHyb += max(rasterSpecSampleHyb.rgb, float3(0.0f, 0.0f, 0.0f)) * (skinFuzzShareHyb * rtSpecBlendHyb);
            }
            else if (rasterSpecSampleHyb.a <= 0.5f && (safeRefl.a < 0.0f || safeRefl.a >= 0.50f))
            {
                deltaSpecHyb = rtSpecHyb;
            }
        }
    }
    else
    {
        const float4 thinG = tThinGBuf.Load(int3(center, 0));
        const float centerRough = saturate(thinG.b);
        if (safeRefl.a < 0.0f)
        {
            deltaSpecHyb = max(safeRefl.rgb, float3(0.0f, 0.0f, 0.0f));
        }
        else if (safeRefl.a >= hybReflCut)
        {
            const float roughAtten = (centerRough <= 0.08f)
                ? 1.0f
                : (1.0f - 0.30f * smoothstep(0.10f, 0.35f, centerRough));
            deltaSpecHyb = max(safeRefl.rgb, float3(0.0f, 0.0f, 0.0f)) * roughAtten;
        }
    }
    const float4 rasterDiffSampleHyb = hasRasterSplit
        ? tRasterDiffAmb.Load(int3(center, 0))
        : float4(0.0f, 0.0f, 0.0f, 1.0f);
    const bool allowHybridBounce = !hasRasterSplit || (rasterDiffSampleHyb.a > 0.5f);
    const float3 bounceRgb = allowHybridBounce
        ? (hasDiffGiTex
            ? (hasSplitDiffGi ? min(splitDiffRgb, float3(3.0f, 3.0f, 3.0f)) : float3(0.0f, 0.0f, 0.0f))
            : ((safeRefl.a >= 0.0f && safeRefl.a < 0.05f)
                ? min(max(safeRefl.rgb, float3(0.0f, 0.0f, 0.0f)), float3(3.0f, 3.0f, 3.0f))
                : float3(0.0f, 0.0f, 0.0f)))
        : float3(0.0f, 0.0f, 0.0f);
    const float3 outRgb = (deltaSpecHyb + bounceRgb + effRestirRgb) * transmittance + waterRtDelta;
    if (dot(outRgb, outRgb) <= 1e-8f && !hasWaterRtDelta)
    {
        discard;
    }
    return float4(outRgb, 0.0f);
}
)");
    return kDxrHdrReflectionCompositeHlsl.c_str();
}

const char* firedodoGetDxrDenoiseHlsl() noexcept
{
    static const std::string kDxrDenoiseHlsl = std::string(R"(
// Wildfire Phase 2: ReBLUR / RR-Class Vendor-Agnostic Split Demodulated D3D12 Denoiser
// Supports independent Specular Reflection and Diffuse GI channels with:
//   - Albedo/Specular demodulation before filtering & crisp remodulation on final pass
//   - 3x3 bilateral firefly soft-clamp prior to temporal accumulation
//   - 2x2 per-tap plane-distance disocclusion + virtual-hit reflection parallax
//   - Per-pixel historyLength (1/N ramp) + Dual Fast+Main ReBLUR anti-lag history clamp
//   - Hit-distance contact-hardening & grazing reflection-lobe anisotropy
//   - 3-pass (step 1, 2, 4) variance-guided luminance + plane-distance À-Trous filter
cbuffer DxrDenoiseCB : register(b0)
{
    uint  uWidth;
    uint  uHeight;
    uint  uReverseZ;
    uint  uHistoryValid;
    uint  uStepSize;
    uint  uPad0; // bit0=rrBypassSpec, bit1=hasHitDist, bit2=isDiffuse, bit3=hasGuide, bit4=remodulate, bit5=hasLinearHitDistR16, bit6=isRestir, bit7=hasRestirSpecGuide, bit8=specOnlyBuf, bit9=indirectTileList, bit10=diffRestirGiActive
    float uNearZ;
    float uFarZ;
    float uMotionScaleX;
    float uMotionScaleY;
    float uInvWidth;
    float uInvHeight;
    row_major float4x4 uInvViewProj;
    row_major float4x4 uPrevViewProjForCurrCamRel;
    uint  uTileListOffset; // Temporal: maxTiles stride per list (0=disabled); Indirect Atrous/FastCopy: starting slice element offset
    uint  uTileChannelIdx; // Temporal: 0=Specular, 1=Diffuse, 2=ReSTIR; Indirect: unused
    float uFrameDeltaSec;  // Clamped frame delta time in seconds for framerate-independent temporal history
};

Texture2D<float4>       tSrc0            : register(t0);
Texture2D<float4>       tThinGBuf        : register(t1);
Texture2D<float>        tDepth0          : register(t2);
Texture2D<float2>       tVelocity        : register(t3);
Texture2D<float4>       tPrevHist        : register(t4);
Texture2D<float>        tPrevDepth       : register(t5);
Texture2D<float4>       tHitDist         : register(t6);
Texture2D<float4>       tPrevFastHist    : register(t7);
Texture2D<float2>       tPrevMoments     : register(t8);
Texture2D<float4>       tGuide           : register(t9);
Texture2D<float>        tRrHitDist       : register(t10);
Texture2D<uint>         tTileClass       : register(t11);
StructuredBuffer<uint>  tTileList        : register(t12);
SamplerState            gLinClamp        : register(s0);
RWTexture2D<float4>     uOut0            : register(u0);
RWTexture2D<float>      uOutDepth        : register(u1);
RWTexture2D<float4>     uOutFastHist     : register(u2);
RWTexture2D<float2>     uOutMoments      : register(u3);
RWTexture2D<uint>       uOutTileClass    : register(u4);
RWStructuredBuffer<uint> uOutTileLists   : register(u5);
RWStructuredBuffer<uint> uOutIndirectArgs: register(u6);

// Tile-class encoding written by CSDxrDenoiseTemporalMain into uOutTileClass (R8_UINT):
//   0 = TILE_ZERO            (all sky / alpha-inactive -> 0 SRV loads, skipped on intermediate passes)
//   1 = TILE_BYPASS          (mirror / RR-bypass / mixed horizon zero-lit -> 1-tap copy, no filter)
//   2 = TILE_NARROW          (shiny rough<=0.12 or converged diffuse -> step 1+2 only, skip step>=4)
//   3 = TILE_WIDE            (full Atrous filter chain)
//   4 = TILE_RESTIR_ZERO_LIT (all-64 settled zero-energy ReSTIR pixels -> 0 SRV loads, writes (0,0,0,1))
// 12 indirect DispatchArguments slices in uOutIndirectArgs (3 uints each) & uOutTileLists (stride uTileListOffset):
//   Spec:   0=ACTIVE, 1=WIDE, 2=BYPASS, 3=NARROW, 4=ZERO
//   Diff:   5=ACTIVE, 6=WIDE, 7=NARROW, 8=ZERO
//   ReSTIR: 9=ACTIVE, 10=BYPASS_OR_ZEROLIT, 11=ZERO
groupshared uint   sTemporalTileMask;
groupshared float4 sTmpSrc[100];
groupshared float  sTmpLinZ[100];
groupshared float4 sTmpNormRough[100];
groupshared float4 sLds1Src[144];
groupshared float  sLds1LinZ[144];
groupshared float4 sLds1NormRough[144];
groupshared float  sLds1Var[144];
groupshared float4 sLds2Src[256];
groupshared float  sLds2LinZ[256];
groupshared float4 sLds2NormRough[256];
groupshared float  sLds2Var[256];

[numthreads(12, 1, 1)]
void CSDxrDenoiseResetIndirectMain(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x < 12u)
    {
        const uint b = dtid.x * 3u;
        uOutIndirectArgs[b + 0u] = 0u;
        uOutIndirectArgs[b + 1u] = 1u;
        uOutIndirectArgs[b + 2u] = 1u;
    }
}

void dxrDenoiseAppendTile(uint sliceIdx, uint packedTile)
{
    uint dst = 0u;
    InterlockedAdd(uOutIndirectArgs[sliceIdx * 3u], 1u, dst);
    if (dst < uTileListOffset)
    {
        uOutTileLists[sliceIdx * uTileListOffset + dst] = packedTile;
    }
}

float dxrLuma(float3 c)
{
    return dot(max(c, 0.0f), float3(0.2126f, 0.7152f, 0.0722f));
}

float3 dxrDenoiseReconstructCamRel(float2 uv, float rawD)
{
    const float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    const float4 h = mul(uInvViewProj, float4(ndc, rawD, 1.0f));
    const float invW = (abs(h.w) > 1e-7f) ? (1.0f / h.w) : 1e7f;
    return h.xyz * invW;
}

float3 dxrDenoiseCamRelFromLinZ(float2 uv, float linZ)
{
    const float nz = max(uNearZ, 0.01f);
    const float fz = max(uFarZ, nz + 1.0f);
    const float zSafe = max(linZ, nz);
    const float invSpan = rcp(max(fz - nz, 1.0f));
    const float rawD = (uReverseZ != 0u)
        ? saturate(((nz * fz) / zSafe - nz) * invSpan)
        : saturate((fz - (nz * fz) / zSafe) * invSpan);
    return dxrDenoiseReconstructCamRel(uv, rawD);
}

// Compute centerPos, centerRayDir, and exact 1-px screen-space ray derivatives from a SINGLE
// mul(uInvViewProj, ...) instead of 3 separate 4x4 matrix multiplies + 3 rawD conversions.
void dxrDenoiseRayBasisFromLinZ(
    float2 uv,
    float linZ,
    out float3 outCenterPos,
    out float3 outCenterRayDir,
    out float3 outDPosDxPerZ,
    out float3 outDPosDyPerZ)
{
    const float nz = max(uNearZ, 0.01f);
    const float fz = max(uFarZ, nz + 1.0f);
    const float zSafe = max(linZ, nz);
    const float invSpan = rcp(max(fz - nz, 1.0f));
    const float rawD = (uReverseZ != 0u)
        ? saturate(((nz * fz) / zSafe - nz) * invSpan)
        : saturate((fz - (nz * fz) / zSafe) * invSpan);
    const float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    const float4 h0 = mul(uInvViewProj, float4(ndc, rawD, 1.0f));
    const float invW0 = (abs(h0.w) > 1e-7f) ? rcp(h0.w) : 1e7f;
    outCenterPos = h0.xyz * invW0;
    const float invLinZ = rcp(max(linZ, 1e-4f));
    outCenterRayDir = outCenterPos * invLinZ;
    const float4 hDx = h0 + uInvViewProj[0] * (2.0f * uInvWidth);
    const float4 hDy = h0 + uInvViewProj[1] * (-2.0f * uInvHeight);
    const float invWDx = (abs(hDx.w) > 1e-7f) ? rcp(hDx.w) : 1e7f;
    const float invWDy = (abs(hDy.w) > 1e-7f) ? rcp(hDy.w) : 1e7f;
    outDPosDxPerZ = (hDx.xyz * invWDx - outCenterPos) * invLinZ;
    outDPosDyPerZ = (hDy.xyz * invWDy - outCenterPos) * invLinZ;
}

bool dxrDenoiseProjectPrevUv(float3 posCamRel, out float2 outPrevUv)
{
    outPrevUv = float2(-1.0f, -1.0f);
    const float4 prevClip = mul(uPrevViewProjForCurrCamRel, float4(posCamRel, 1.0f));
    if (!isfinite(prevClip.w) || prevClip.w <= 1e-4f)
    {
        return false;
    }
    const float2 prevNdc = prevClip.xy / prevClip.w;
    outPrevUv = float2(0.5f + 0.5f * prevNdc.x, 0.5f - 0.5f * prevNdc.y);
    return !any(isnan(outPrevUv)) && !any(isinf(outPrevUv)) &&
           outPrevUv.x >= 0.0005f && outPrevUv.x <= 0.9995f &&
           outPrevUv.y >= 0.0005f && outPrevUv.y <= 0.9995f;
}

bool dxrDenoiseIsSkyDepth(float rawD)
{
    return (uReverseZ != 0u) ? (rawD <= 1e-6f) : (rawD >= 0.999999f);
}

float dxrLinearizeDepth(float rawD)
{
    const float nz = max(uNearZ, 0.01f);
    const float fz = max(uFarZ, nz + 1.0f);
    const float denom = (uReverseZ != 0u)
        ? (rawD * (fz - nz) + nz)
        : (fz - rawD * (fz - nz));
    return (nz * fz) / max(denom, 1e-6f);
}

float3 dxrDenoiseDecodeNormal(float2 enc)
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

float4 dxrSanitizeColor(float4 c)
{
    return (all(isfinite(c))) ? c : float4(0.0f, 0.0f, 0.0f, 0.0f);
}

float dxrLoadLinearHitDist(int2 px, out bool outValid)
{
    outValid = false;
    if ((uPad0 & 32u) != 0u)
    {
        const float hd = tRrHitDist.Load(int3(px, 0));
        if (isfinite(hd) && hd > 1e-4f)
        {
            outValid = true;
            return hd;
        }
    }
    if ((uPad0 & 2u) != 0u)
    {
        const float4 hdPack = tHitDist.Load(int3(px, 0));
        if (hdPack.a > 0.5f)
        {
            outValid = true;
            return max(hdPack.b, 0.0f);
        }
    }
    return 0.0f;
}

float3 dxrDemodSpec(float3 rgb, int2 px, bool hasGuide)
{
    const float3 clean = max(rgb, 0.0f);
    if (!hasGuide)
    {
        return min(clean, float3(40.0f, 40.0f, 40.0f));
    }
    const float3 g = max(tGuide.Load(int3(px, 0)).rgb, float3(0.04f, 0.04f, 0.04f));
    return min(clean / g, float3(40.0f, 40.0f, 40.0f));
}

// Combined diffuse + specular reflectance guide for ReSTIR DI demodulation/remodulation:
// preserves crisp matte wallpaper textures while preventing 16x noise amplification on dark glossy
// ceramics and brushed metals (tGuide = rrDiffuseAlbedo, tHitDist = rrSpecularAlbedo when bit7 is set).
float3 dxrRestirGuideRgb(int2 px, float rough, bool hasGuide, bool hasRestirSpecGuide)
{
    if (!hasGuide && !hasRestirSpecGuide)
    {
        return float3(1.0f, 1.0f, 1.0f);
    }
    const float gloss = 1.0f - saturate(rough * 1.6f);
    const float floorV = lerp(0.06f, 0.22f, gloss * gloss);
    const float3 dRgb = hasGuide ? max(tGuide.Load(int3(px, 0)).rgb, float3(0.0f, 0.0f, 0.0f)) : float3(0.0f, 0.0f, 0.0f);
    const float3 sRgb = hasRestirSpecGuide ? max(tHitDist.Load(int3(px, 0)).rgb, float3(0.0f, 0.0f, 0.0f)) : float3(0.0f, 0.0f, 0.0f);
    return max(dRgb + sRgb, float3(floorV, floorV, floorV));
}

float3 dxrDemodRestir(float3 rgb, int2 px, float rough, bool hasGuide, bool hasRestirSpecGuide)
{
    const float3 clean = max(rgb, 0.0f);
    const float3 g = dxrRestirGuideRgb(px, rough, hasGuide, hasRestirSpecGuide);
    return min(clean / g, float3(40.0f, 40.0f, 40.0f));
}

// Bump-tolerant diffuse GI normal weight: tangent-space plaster/brick/stucco normal maps (0..22 deg,
// dot >= 0.92) retain 0.72..1.00 weight so ReBLUR never starves into blotches on bumped walls, while
// 60..90 deg wall/ceiling corners still drop cleanly to 0.000 (zero corner bleed).
float dxrDiffuseNormalWeight(float ndot)
{
    const float t = saturate((ndot - 0.15f) * (1.0f / 0.85f));
    const float t2 = t * t;
    return t2 * t2;
}

// Min-slope depth-derived geometric plane normal for Diffuse GI planeDist: stays locked to the true
// macro wall/ceiling plane across normal-mapped plaster/brick relief (0 bump tilt even at step=16..32)
// while picking the in-plane side next to silhouette/molding edges so 5cm window frames stay razor-sharp.
float3 dxrDiffuseGeomPlaneNormal(
    float3 worldN,
    float linZ,
    float3 centerPos,
    float3 centerRayDir,
    float3 dPosDxPerZ,
    float3 dPosDyPerZ,
    float zL,
    float zR,
    float zU,
    float zD)
{
    const float dzL = (zL < 5e5f) ? abs(linZ - zL) : 1e30f;
    const float dzR = (zR < 5e5f) ? abs(zR - linZ) : 1e30f;
    const float dzU = (zU < 5e5f) ? abs(linZ - zU) : 1e30f;
    const float dzD = (zD < 5e5f) ? abs(zD - linZ) : 1e30f;
    const float minDzX = min(dzL, dzR);
    const float minDzY = min(dzU, dzD);
    const float3 viewDirG = normalize(-centerPos + float3(0.0f, 0.0f, 1e-6f));
    const float invNdvG = clamp(rcp(max(saturate(abs(dot(worldN, viewDirG))), 0.12f)), 1.0f, 8.0f);
    const float maxDerivDz = max(linZ * 0.04f * invNdvG, 0.04f * invNdvG);
    if (minDzX > maxDerivDz || minDzY > maxDerivDz)
    {
        return worldN;
    }
    const float3 dX = (dzR < dzL)
        ? ((centerRayDir + dPosDxPerZ) * zR - centerPos)
        : (centerPos - (centerRayDir - dPosDxPerZ) * zL);
    const float3 dY = (dzD < dzU)
        ? ((centerRayDir + dPosDyPerZ) * zD - centerPos)
        : (centerPos - (centerRayDir - dPosDyPerZ) * zU);
    float3 gN = cross(dX, dY);
    const float gLenSq = dot(gN, gN);
    if (gLenSq <= 1e-12f || !isfinite(gLenSq))
    {
        return worldN;
    }
    gN *= rsqrt(gLenSq);
    const float gDot = dot(gN, worldN);
    if (gDot < 0.0f)
    {
        gN = -gN;
    }
    return (abs(gDot) > 0.50f) ? gN : worldN;
}
)") + std::string(R"(
[numthreads(8, 8, 1)]
void CSDxrDenoiseTemporalMain(
    uint3 dtid : SV_DispatchThreadID,
    uint3 gid  : SV_GroupID,
    uint  gidx : SV_GroupIndex)
{
    if (gidx == 0u)
    {
        sTemporalTileMask = 0u;
    }
    GroupMemoryBarrierWithGroupSync();

    uint localTileBits = 0u;
    const bool rrBypassSpecular    = ((uPad0 & 1u) != 0u);
    const bool isDiffuse           = ((uPad0 & 4u) != 0u);
    const bool hasGuide            = ((uPad0 & 8u) != 0u);
    const bool isRestir            = ((uPad0 & 64u) != 0u);
    const bool hasRestirSpecGuide  = isRestir && ((uPad0 & 128u) != 0u);
    const bool specOnlyBuf         = ((uPad0 & 256u) != 0u);
    const bool isRestirGiDiff      = isDiffuse && ((uPad0 & 1024u) != 0u);
    const float reflAlphaCut       = specOnlyBuf ? 0.005f : 0.05f;

    const int2 maxCoord = int2(max(int(uWidth) - 1, 0), max(int(uHeight) - 1, 0));
    const int2 tileOrigin = int2(gid.xy) * 8;
    const int2 ldsOrigin = tileOrigin - int2(1, 1);

    // Cooperative 10x10 LDS tile preload (100 texels / 64 threads = 1.56 loads/thread vs 9 uncached
    // loads/thread for tDepth0, tSrc0, tThinGBuf, and tGuide across all 3 Temporal channels).
    for (uint li = gidx; li < 100u; li += 64u)
    {
        const int2 lp = clamp(ldsOrigin + int2(int(li % 10u), int(li / 10u)), int2(0, 0), maxCoord);
        const float lRawD = tDepth0.Load(int3(lp, 0));
        if (dxrDenoiseIsSkyDepth(lRawD))
        {
            sTmpLinZ[li] = 1e6f;
            sTmpSrc[li] = float4(0.0f, 0.0f, 0.0f, 0.0f);
            sTmpNormRough[li] = float4(0.0f, 0.0f, 1.0f, 1.0f);
        }
        else
        {
            sTmpLinZ[li] = dxrLinearizeDepth(lRawD);
            const float4 lRaw = dxrSanitizeColor(tSrc0.Load(int3(lp, 0)));
            const bool lInactive = isDiffuse
                ? (lRaw.a <= 0.01f)
                : (isRestir
                    ? (lRaw.a <= 0.5f)
                    : (lRaw.a < 0.0f || (specOnlyBuf && lRaw.a < reflAlphaCut)));
            if (lInactive)
            {
                sTmpSrc[li] = float4(max(lRaw.rgb, 0.0f), lRaw.a);
                sTmpNormRough[li] = float4(0.0f, 0.0f, 1.0f, 1.0f);
            }
            else
            {
                const float3 lGb = tThinGBuf.Load(int3(lp, 0)).xyz;
                const float lRough = saturate(lGb.z);
                float3 lDemod = max(lRaw.rgb, 0.0f);
                if (isDiffuse)
                {
                    lDemod = min(lDemod, float3(40.0f, 40.0f, 40.0f));
                }
                else if (isRestir)
                {
                    lDemod = dxrDemodRestir(lRaw.rgb, lp, lRough, hasGuide, hasRestirSpecGuide);
                }
                else if (lRaw.a >= reflAlphaCut)
                {
                    lDemod = dxrDemodSpec(lRaw.rgb, lp, hasGuide);
                }
                sTmpSrc[li] = float4(lDemod, lRaw.a);
                sTmpNormRough[li] = float4(dxrDenoiseDecodeNormal(lGb.xy), lRough);
            }
        }
    }
    GroupMemoryBarrierWithGroupSync();

    bool runAccum = (dtid.x < uWidth && dtid.y < uHeight);
    const int2 px = int2(dtid.xy);
    const int lcx = int(dtid.x - gid.x * 8u) + 1;
    const int lcy = int(dtid.y - gid.y * 8u) + 1;
    const uint cLdsIdx = uint(lcy * 10 + lcx);
    float rawD = 0.0f;
    float linZ = 1e6f;
    float4 raw = float4(0.0f, 0.0f, 0.0f, 0.0f);
    float4 normRough = float4(0.0f, 0.0f, 1.0f, 1.0f);
    float rough = 1.0f;

    if (runAccum)
    {
        linZ = sTmpLinZ[cLdsIdx];
        if (linZ > 5e5f)
        {
            if (!isDiffuse && !isRestir)
            {
                uOutDepth[px] = 1e6f;
            }
            uOut0[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
            uOutFastHist[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
            uOutMoments[px] = float2(0.0f, 0.0f);
            localTileBits = 8u;
            runAccum = false;
        }
    }

    if (runAccum)
    {
        rawD = tDepth0.Load(int3(px, 0));
        if (!isDiffuse && !isRestir)
        {
            uOutDepth[px] = linZ;
        }
        raw = sTmpSrc[cLdsIdx];
        normRough = sTmpNormRough[cLdsIdx];
        rough = normRough.w;

        if (isDiffuse)
        {
            if (raw.a <= 0.01f)
            {
                uOut0[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
                uOutFastHist[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
                uOutMoments[px] = float2(0.0f, 0.0f);
                localTileBits = 8u;
                runAccum = false;
            }
        }
        else if (isRestir)
        {
            if (raw.a <= 0.5f)
            {
                uOut0[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
                uOutFastHist[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
                uOutMoments[px] = float2(0.0f, 0.0f);
                localTileBits = 8u;
                runAccum = false;
            }
        }
        else
        {
            // Bypass sharp mirrors and DLSS-RR specular pixels untouched, but never bypass normal-mapped
            // rigged dielectrics (e.g. glossy hair/clothing with rough <= 0.08) so 1-spp sky spikes denoise cleanly.
            const float bypassRigTagT = (rough <= 0.08f && !rrBypassSpecular && hasGuide && saturate(tThinGBuf.Load(int3(px, 0)).a) < 0.20f)
                ? tGuide.Load(int3(px, 0)).a
                : 1.0f;
            const bool allowSharpBypassT = rrBypassSpecular ||
                (rough <= 0.08f && !(bypassRigTagT > 0.10f && bypassRigTagT < 0.875f));
            if (raw.a < 0.0f || (raw.a >= reflAlphaCut && allowSharpBypassT))
            {
                uOut0[px] = dxrSanitizeColor(tSrc0.Load(int3(px, 0)));
                uOutFastHist[px] = float4(0.0f, 0.0f, 0.0f, 32.0f);
                uOutMoments[px] = float2(0.0f, 0.0f);
                localTileBits = 33u; // pxIsBypass | pxHasNonZero
                runAccum = false;
            }
            else if ((specOnlyBuf && raw.a < reflAlphaCut) ||
                (raw.a < 0.01f && dot(max(raw.rgb, 0.0f), float3(1.0f, 1.0f, 1.0f)) <= 1e-6f))
            {
                uOut0[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
                uOutFastHist[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
                uOutMoments[px] = float2(0.0f, 0.0f);
                localTileBits = 8u;
                runAccum = false;
            }
        }
    }

    if (runAccum)
    {
    const bool isRefl = (!isDiffuse && !isRestir && raw.a >= reflAlphaCut);
    const float3 worldN = normRough.xyz;
    const float2 uv = (float2(px) + 0.5f) * float2(uInvWidth, uInvHeight);
    const float3 surfPosCamRel = dxrDenoiseReconstructCamRel(uv, rawD);

    const float3 centerDemodRaw = raw.rgb;
    const float invTempDepthDenom = rcp(max(linZ * 0.05f, 0.03f));
    const float roughExpScale = isRefl ? 8.0f : (isRestir ? 5.0f : 0.0f);

    // 3x3 bilateral neighborhood moments in demodulated space straight from 10x10 LDS (0 VRAM loads)
    // for center-excluded firefly clamping and uncorrupted ReBLUR anti-lag box statistics.
    float3 nbM1 = float3(0.0f, 0.0f, 0.0f);
    float3 nbM2 = float3(0.0f, 0.0f, 0.0f);
    float nbLumaM1 = 0.0f;
    float nbLumaM2 = 0.0f;
    float nbSumW = 0.0f;
    float nbFfLumaM1 = 0.0f;
    float nbFfLumaM2 = 0.0f;
    float nbFfSumW = 0.0f;
    uint nbValidCnt = 0u;
    [unroll]
    for (int dy = -1; dy <= 1; ++dy)
    {
        const int rowLds = (lcy + dy) * 10 + lcx;
        [unroll]
        for (int dx = -1; dx <= 1; ++dx)
        {
            if (dx == 0 && dy == 0) { continue; }
            const uint nbLdsIdx = uint(rowLds + dx);
            const float nbLinZ = sTmpLinZ[nbLdsIdx];
            if (nbLinZ > 5e5f)
            {
                continue;
            }
            const float4 nb = sTmpSrc[nbLdsIdx];
            if (isDiffuse)
            {
                if (nb.a <= 0.01f) { continue; }
            }
            else if (isRestir)
            {
                if (nb.a <= 0.5f) { continue; }
            }
            else
            {
                if (nb.a < 0.0f) { continue; }
                const bool nbIsRefl = (nb.a >= reflAlphaCut);
                if (nbIsRefl != isRefl) { continue; }
            }
            const float4 nbNr = sTmpNormRough[nbLdsIdx];
            const float3 nbN = nbNr.xyz;
            const float nbRough = nbNr.w;
            const float ndotNb = saturate(dot(nbN, worldN));
            const float wDepthRough = exp(-(abs(nbLinZ - linZ) * invTempDepthDenom + abs(nbRough - rough) * roughExpScale));
            const float wNorm = isDiffuse
                ? dxrDiffuseNormalWeight(ndotNb)
                : pow(ndotNb, isRefl ? 8.0f : 16.0f);
            const float wNormFf = isDiffuse ? wNorm : pow(ndotNb, 8.0f);
            const float w = wDepthRough * wNorm;
            const float wFf = wDepthRough * wNormFf;
            if (wFf <= 1e-4f)
            {
                continue;
            }
            const float3 nbRgb = nb.rgb;
            const float nbL = dxrLuma(nbRgb);
            nbFfLumaM1 += nbL * wFf;
            nbFfLumaM2 += (nbL * nbL) * wFf;
            nbFfSumW += wFf;
            if (wFf > 0.08f)
            {
                ++nbValidCnt;
            }
            if (w > 1e-5f)
            {
                nbM1 += nbRgb * w;
                nbM2 += (nbRgb * nbRgb) * w;
                nbLumaM1 += nbL * w;
                nbLumaM2 += (nbL * nbL) * w;
                nbSumW += w;
            }
        }
    }

    // Motion vector reprojection + virtual-hit specular parallax (using camera-motion-corrected expectedPrevZ)
    // evaluated BEFORE the firefly filter so sparse dark-scene lighting can compare against the pixel's own
    // accumulated temporal history instead of being truncated purely by dark spatial neighbors.
    const float4 prevSurfClip = mul(uPrevViewProjForCurrCamRel, float4(surfPosCamRel, 1.0f));
    const float expectedPrevZ = (isfinite(prevSurfClip.w) && prevSurfClip.w > 1e-3f) ? prevSurfClip.w : linZ;
    const float2 velPx = tVelocity.Load(int3(px, 0));
    const float2 surfPrevUv = uv + velPx * float2(uMotionScaleX, uMotionScaleY);
    float2 chosenPrevUv = surfPrevUv;
    bool usingVirtualParallax = false;
    if (uHistoryValid != 0u && isRefl)
    {
        bool hitValid = false;
        const float hitDist = dxrLoadLinearHitDist(px, hitValid);
        const float surfDistSq = dot(surfPosCamRel, surfPosCamRel);
        if (hitValid && isfinite(surfDistSq) && surfDistSq > 1e-6f && hitDist > 0.02f)
        {
            const float3 virtPosCamRel = surfPosCamRel + (surfPosCamRel * rsqrt(surfDistSq)) * hitDist;
            float2 virtPrevUv = surfPrevUv;
            if (dxrDenoiseProjectPrevUv(virtPosCamRel, virtPrevUv))
            {
                const float parallaxWeight = 1.0f - smoothstep(0.10f, 0.48f, rough);
                const float2 blendedPrevUv = lerp(surfPrevUv, virtPrevUv, parallaxWeight);
                const float virtShiftPx = length((blendedPrevUv - surfPrevUv) * float2(float(uWidth), float(uHeight)));
                const float virtPrevLinZ = tPrevDepth.SampleLevel(gLinClamp, blendedPrevUv, 0.0f);
                if (virtShiftPx >= 0.08f &&
                    isfinite(virtPrevLinZ) && virtPrevLinZ < 1e5f &&
                    abs(virtPrevLinZ - expectedPrevZ) <= max(expectedPrevZ * 0.14f, 0.14f))
                {
                    chosenPrevUv = blendedPrevUv;
                    usingVirtualParallax = (parallaxWeight > 0.05f);
                }
            }
        }
    }

    // 2x2 bilinear footprint sampling with camera-motion-corrected depth & class disocclusion rejection.
    bool   hasHistRef = false;
    float4 prevMain = float4(0.0f, 0.0f, 0.0f, 0.0f);
    float4 prevFast = float4(0.0f, 0.0f, 0.0f, 0.0f);
    float2 prevMom  = float2(0.0f, 0.0f);
    if (uHistoryValid != 0u &&
        !any(isnan(chosenPrevUv)) && !any(isinf(chosenPrevUv)) &&
        chosenPrevUv.x >= 0.0005f && chosenPrevUv.x <= 0.9995f &&
        chosenPrevUv.y >= 0.0005f && chosenPrevUv.y <= 0.9995f)
    {
        const float2 prevPosF = chosenPrevUv * float2(float(uWidth), float(uHeight)) - 0.5f;
        const int2 p00 = int2(floor(prevPosF));
        const float2 fracP = saturate(prevPosF - float2(p00));
        const float tapBilin[4] = {
            (1.0f - fracP.x) * (1.0f - fracP.y),
            fracP.x * (1.0f - fracP.y),
            (1.0f - fracP.x) * fracP.y,
            fracP.x * fracP.y
        };
        const int2 tapOff[4] = { int2(0, 0), int2(1, 0), int2(0, 1), int2(1, 1) };
        const float surfDistSqDt = dot(surfPosCamRel, surfPosCamRel);
        const float surfNdotVDt = (surfDistSqDt > 1e-6f)
            ? saturate(abs(dot(worldN, -surfPosCamRel * rsqrt(surfDistSqDt))))
            : 1.0f;
        const float grazingSlopeZ = isDiffuse
            ? (expectedPrevZ * clamp(rcp(max(surfNdotVDt, 0.10f)) - 1.0f, 0.0f, 9.0f) * 0.015f)
            : (expectedPrevZ * clamp(rcp(max(surfNdotVDt, 0.25f)) - 1.0f, 0.0f, 3.0f) * 0.015f);
        const float depthTol = usingVirtualParallax
            ? max(expectedPrevZ * 0.14f, 0.14f)
            : (max(expectedPrevZ * 0.025f, 0.035f) + grazingSlopeZ);

        float4 accMain = float4(0.0f, 0.0f, 0.0f, 0.0f);
        float4 accFast = float4(0.0f, 0.0f, 0.0f, 0.0f);
        float2 accMom  = float2(0.0f, 0.0f);
        float  accW    = 0.0f;
        bool   anyTapFgOcc = false;

        [unroll]
        for (int ti = 0; ti < 4; ++ti)
        {
            const int2 tp = clamp(p00 + tapOff[ti], int2(0, 0), maxCoord);
            const float prevZ = tPrevDepth.Load(int3(tp, 0));
            if (!isfinite(prevZ) || prevZ > 1e5f)
            {
                continue;
            }
            if (prevZ < expectedPrevZ - depthTol)
            {
                anyTapFgOcc = true;
                continue;
            }
            if (abs(prevZ - expectedPrevZ) > depthTol)
            {
                continue;
            }
            const float4 pm = tPrevHist.Load(int3(tp, 0));
            const float4 pf = tPrevFastHist.Load(int3(tp, 0));
            const float2 mo = tPrevMoments.Load(int3(tp, 0));
            if (!all(isfinite(pm)) || !all(isfinite(pf)) || !all(isfinite(mo)))
            {
                continue;
            }
            const bool tapClassOk = isDiffuse
                ? (pm.a > 0.01f && pf.a > 0.5f)
                : (isRestir
                    ? (pm.a > 0.5f && pf.a > 0.5f)
                    : (isRefl ? (pm.a >= reflAlphaCut && pf.a > 0.5f) : (pm.a >= 0.0f && pm.a < reflAlphaCut && pf.a > 0.5f)));
            if (!tapClassOk)
            {
                continue;
            }
            const float w = tapBilin[ti];
            accMain += pm * w;
            accFast += pf * w;
            accMom  += mo * w;
            accW    += w;
        }

        const float minHistAccW = anyTapFgOcc ? 0.55f : 0.10f;
        if (accW > minHistAccW)
        {
            const float invW = 1.0f / accW;
            prevMain = accMain * invW;
            prevFast = accFast * invW;
            prevMom  = accMom  * invW;
            hasHistRef = true;
        }
    }
)") + std::string(R"(
    // Center-excluded dark-safe + history-aware firefly clamp: excluding (0,0) fixes the 3x3 single-pixel
    // outlier blind spot while comparing against the pixel's own temporal history moments preserves genuine
    // sparse dark-scene lighting (small lamps / dim bounces) instead of crushing it against black neighbors.
    const float centerRawL = dxrLuma(centerDemodRaw);
    const float nbMeanL = (nbFfSumW > 1e-5f) ? (nbFfLumaM1 / nbFfSumW) : centerRawL;
    const float nbStdL = sqrt(max((nbFfSumW > 1e-5f) ? (nbFfLumaM2 / nbFfSumW - nbMeanL * nbMeanL) : 0.0f, 0.0f));
    const float prevHistL = hasHistRef ? max(dxrLuma(max(prevMain.rgb, 0.0f)), max(prevMom.x, 0.0f)) : 0.0f;
    const float prevHistStdL = hasHistRef ? sqrt(max(prevMom.y - prevMom.x * prevMom.x, 0.0f)) : 0.0f;
    const float ffRefMeanL = hasHistRef ? max(nbMeanL, prevHistL) : nbMeanL;
    const float ffRefStdL = hasHistRef ? max(nbStdL, prevHistStdL) : nbStdL;
    const float guideRigTag = hasGuide ? tGuide.Load(int3(px, 0)).a : 1.0f;
    const bool isRiggedDenoisePx = hasGuide && (guideRigTag > 0.10f) && (guideRigTag < 0.875f) &&
        !(isRestir && rough <= 0.05f && guideRigTag >= 0.625f);
    const bool isRiggedCutDenoisePx = hasGuide && (guideRigTag > 0.10f) && (guideRigTag < 0.625f);
    // Wildfire PT Phase 3.1 + Dark-Wall Stability: Under ReSTIR GI, relax fireflyCap and anti-lag box
    // moderately via sigma/relative bounds so sparse small lights retain ~95-100% energy while keeping a
    // tight dark-surface absolute floor (0.090 vs old 0.50) so 1-spp bounce-2 spikes cannot smear into
    // 20-30px cloudy blotches across dim walls during camera motion or when still. On rigged hair and
    // attachments (guideRigTag < 0.875), disable the wide ReSTIR GI relaxation so 1-spp GI/ReSTIR spikes
    // cannot smear across 6-pass Atrous into pulsing glowing blobs on dim hair.
    // Keep strict specular/ReSTIR firefly suppression on rigged cutouts, while matching solid-rigged
    // diffuse GI bounds so outdoor sky GI on alpha-masked hair is not clamped below adjacent solid hair.
    const bool strictRigCutSpecClamp = isRiggedCutDenoisePx && !isDiffuse;
    const float ffRelScale = isRiggedDenoisePx
        ? (strictRigCutSpecClamp ? 1.45f : 1.65f)
        : (isRestirGiDiff ? 4.5f : (isDiffuse ? 1.85f : (isRestir ? 1.95f : 1.85f)));
    const float ffSigScale = isRiggedDenoisePx
        ? (strictRigCutSpecClamp ? 1.50f : 1.80f)
        : (isRestirGiDiff ? 5.0f : (isDiffuse ? 2.10f : (isRestir ? 2.25f : 2.05f)));
    // Fynd 15 (club-safe dark balance): Allow dark-surface diffuse/ReSTIR sparse lighting (< 8% hit rate)
    // to bootstrap out of zero history via temporal moment tracking without letting 1-spp bounce spikes
    // accumulate into bright hazy ambient wash across dark club floors and walls.
    const float ffAbsFloor = isRestirGiDiff ? 0.120f : (isDiffuse ? 0.045f : (isRestir ? 0.030f : 0.018f));
    const float effFfAbsFloor = isRiggedDenoisePx
        ? (strictRigCutSpecClamp ? 0.015f : (isDiffuse ? 0.030f : 0.025f))
        : ffAbsFloor;
    const float histSparseAllowance = (hasHistRef && (isDiffuse || isRestir))
        ? (isRiggedDenoisePx
            ? (strictRigCutSpecClamp
                ? max(prevHistL * 1.55f, prevHistL + 1.5f * prevHistStdL)
                : max(prevHistL * 1.85f, prevHistL + 2.0f * prevHistStdL))
            : (isRestirGiDiff
                ? max(prevHistL * 7.5f, prevHistL + 5.0f * prevHistStdL)
                : max(prevHistL * 6.0f, prevHistL + 3.5f * prevHistStdL)))
        : 0.0f;
    const float coldFallbackCap = isRiggedDenoisePx
        ? (strictRigCutSpecClamp ? 0.85f : (isDiffuse ? 1.35f : 1.10f))
        : (isDiffuse ? 1.4f : 1.6f);
    const float fireflyCap = (nbFfSumW >= 1.25f && nbValidCnt >= 3u)
        ? (max(max(ffRefMeanL + ffSigScale * ffRefStdL, ffRefMeanL * ffRelScale), histSparseAllowance) + effFfAbsFloor)
        : (hasHistRef
            ? (max(max(prevHistL + ffSigScale * prevHistStdL, prevHistL * ffRelScale), histSparseAllowance) + max(effFfAbsFloor, isRiggedDenoisePx ? 0.05f : 0.20f))
            : ((nbValidCnt > 0u && nbFfSumW > 0.10f)
                ? (max(nbMeanL + ffSigScale * nbStdL, nbMeanL * ffRelScale) + max(effFfAbsFloor, isRiggedDenoisePx ? 0.06f : 0.25f))
                : coldFallbackCap));
    const float3 centerRgb = (centerRawL > fireflyCap && centerRawL > 1e-5f)
        ? (centerDemodRaw * (fireflyCap / centerRawL))
        : centerDemodRaw;
    const float centerL = min(centerRawL, fireflyCap);

    // Combine clamped center with bilateral neighbors so fireflies never poison meanCol/stdCol/varSpatialL.
    const float sumW = nbSumW + 1.5f;
    const float3 meanCol = (nbM1 + centerRgb * 1.5f) / sumW;
    const float3 secondMoment = (nbM2 + (centerRgb * centerRgb) * 1.5f) / sumW;
    const float3 stdCol = sqrt(max(secondMoment - meanCol * meanCol, 0.0f));
    const float meanL = (nbLumaM1 + centerL * 1.5f) / sumW;
    const float varSpatialL = max((nbLumaM2 + (centerL * centerL) * 1.5f) / sumW - meanL * meanL, 0.0f);
    const float stdL = sqrt(varSpatialL);

    // The alpha of bounced light tells how light the surroundings are, so it is smoothed along with the light.
    // On freshly disoccluded Diffuse GI pixels (!hasHistRef), bootstrap Frame 1 from the already-computed
    // 3x3 geometry-weighted spatial mean (NRD ReBLUR cold-start pre-blur: ~9x lower variance on newly
    // revealed ceilings/walls during fast zoom/pan with zero recursive blur on Frame 2+).
    const float3 initDiffRgb = (!hasHistRef && isDiffuse && nbSumW >= 0.75f) ? meanCol : centerRgb;
    float4 outMain = float4(initDiffRgb, isRestir ? 1.0f : saturate(raw.a));
    float4 outFast = float4(initDiffRgb, 1.0f);
    float2 outMom  = float2(centerL, centerL * centerL + varSpatialL);

    // Time-based ReBLUR history memory (reference 60 Hz): scale temporal window in wall-clock
    // seconds so lighting toggles respond consistently at 25-30 fps as well as 60+ fps.
    const float safeFrameDt = (uFrameDeltaSec > 1e-4f && isfinite(uFrameDeltaSec))
        ? clamp(uFrameDeltaSec, 1.0f / 240.0f, 1.0f / 10.0f)
        : (1.0f / 60.0f);
    const float fpsScale = clamp((1.0f / 60.0f) / safeFrameDt, 0.25f, 2.0f);
    const float invFpsScale = rcp(fpsScale);

    if (hasHistRef)
    {
        {

            const float reflMotionPx = length((chosenPrevUv - uv) * float2(float(uWidth), float(uHeight)));
            const float effMotionPx = max(length(velPx), reflMotionPx);
            const float zoomMotionEquiv = (abs(linZ - expectedPrevZ) / max(linZ, 0.25f)) * 40.0f;
            const float restirEffMotionPx = max(effMotionPx, zoomMotionEquiv);

            // Time-based per-pixel historyLength (1/N ramp, reference 60 Hz) with stationary sample-count
            // floors so 20-35 fps 4K Path Tracing never starves Monte Carlo convergence on glossy PBR
            // shine, brushed metal, matte walls, or soft punctual-light shadows while keeping light-toggle
            // step response wall-clock consistent across 30/60/120 fps:
            // - Diffuse GI: Lambertian irradiance is view-independent -> gentle 0.985 motionDecay.
            // - ReSTIR DI: time-based [12, 32] main + >=7 stationary fast history & wide MC deadzone.
            // - Specular: rough=0.5 keeps 32*fpsScale [16, 48]; stationary glossy PBR (rough < 0.35,
            //   where spatial Atrous support is narrow) boosts stationary floor to 24..28 frames.
            const float specMotionT = saturate((effMotionPx - 0.15f) * (1.0f / 2.5f));
            const float restirMotionT = saturate((restirEffMotionPx - 0.15f) * (1.0f / 2.5f));
            const float glossyStaticT = (1.0f - smoothstep(0.18f, 0.42f, rough)) * (1.0f - specMotionT);
            const float specFpsScale = lerp(fpsScale, max(fpsScale, 0.78f), glossyStaticT);
            const float restirNoiseT = saturate(stdL / max(meanL * 0.25f + 0.01f, 0.01f)) * (1.0f - restirMotionT);
            const float restirFastFpsScale = lerp(fpsScale, max(fpsScale, 0.78f), restirNoiseT);
            const float specFastFpsScale = lerp(max(fpsScale, 0.82f), fpsScale, specMotionT);
            const float baseSpecLen = lerp(lerp(18.0f, 32.0f, saturate(rough * 2.0f)), 32.0f, glossyStaticT);
            const float minSpecLen = lerp(12.0f, 24.0f, glossyStaticT);
            const float maxMainLen = isDiffuse
                ? clamp(32.0f * fpsScale, 20.0f, 48.0f)
                : (isRestir
                    ? clamp(lerp(20.0f, 10.0f, restirMotionT) * fpsScale, 12.0f, 32.0f)
                    : clamp(baseSpecLen * specFpsScale, minSpecLen, 48.0f));
            const float motionDecay = isDiffuse
                ? lerp(1.0f, 0.985f, saturate(effMotionPx * (1.0f / 32.0f)))
                : lerp(
                    1.0f,
                    isRestir ? 0.50f : 0.55f,
                    saturate((isRestir ? restirEffMotionPx : effMotionPx) * (isRestir ? (1.0f / 10.0f) : (1.0f / 14.0f))));
            const float prevLen = clamp(prevFast.a, 0.0f, maxMainLen) * motionDecay;
            const float newLen = min(prevLen + 1.0f, maxMainLen);
            const float mainAlpha = max(1.0f / max(newLen, 1.0f), 1.0f / maxMainLen);

            // ReBLUR Fast History drives responsive anti-lag clamping of Main History; keep enough
            // stationary samples on noisy 1-spp GGX/ReSTIR pixels at 20-35 fps while keeping uniform
            // light-toggle response wall-clock consistent across 30/60/120 fps.
            const float maxFastLen = isDiffuse
                ? clamp(10.0f * fpsScale, 6.0f, 16.0f)
                : (isRestir
                    ? clamp(lerp(lerp(7.0f, 8.5f, restirNoiseT), 4.0f, restirMotionT) * restirFastFpsScale, lerp(4.0f, 7.0f, restirNoiseT), 12.0f)
                    : clamp(lerp(10.0f, 4.0f, specMotionT) * specFastFpsScale, lerp(8.0f, 3.0f, specMotionT), 14.0f));
            const float fastLen = min(prevLen + 1.0f, maxFastLen);
            const float fastAlpha = 1.0f / max(fastLen, 1.0f);
            const float3 newFastRgb = lerp(max(prevFast.rgb, 0.0f), centerRgb, fastAlpha);

            // Dynamic anti-lag variance box centered around Fast History blended with spatial mean.
            const float3 lagAnchor = lerp(meanCol, newFastRgb, saturate((fastLen - 1.0f) * (0.30f / clamp(fpsScale, 0.70f, 1.0f))));
            const float lagAnchorL = dxrLuma(lagAnchor);
            const float specKSig = lerp(lerp(3.15f, 3.75f, saturate(rough * 2.2f)), 1.55f, specMotionT);
            const float restirKSig = lerp(3.35f, 1.75f, restirMotionT);
            const float kSig = isRestirGiDiff ? 5.0f : (isDiffuse ? 4.2f : (isRestir ? restirKSig : specKSig));
            const float3 fastDelta = abs(newFastRgb - max(prevMain.rgb, 0.0f));
            const float boxFloor = isRestirGiDiff
                ? max(lagAnchorL * 0.35f, 0.025f)
                : (isDiffuse
                    ? max(lagAnchorL * 0.30f, 0.018f)
                    : (isRestir ? max(lagAnchorL * lerp(0.28f, 0.14f, restirMotionT), 0.012f) : max(lagAnchorL * lerp(0.28f, 0.12f, specMotionT), 0.012f)));
            const float3 boxHalf = max(kSig * stdCol, float3(boxFloor, boxFloor, boxFloor)) + fastDelta * 0.25f;
            const float3 clampedPrevMain = clamp(max(prevMain.rgb, 0.0f), max(lagAnchor - boxHalf, 0.0f), lagAnchor + boxHalf);

            // Pull main slightly faster only when Fast History diverges beyond expected MC noise (light toggle / shadow edge).
            // Under ReSTIR GI, evaluate divergence and deadzone using history + center-excluded neighbor statistics so
            // effMainAlpha stays independent of centerRgb (eliminates sample-correlated negative bias on sparse small
            // lights while keeping light-toggle responsiveness fast).
            const float fastMainDiff = isRestirGiDiff
                ? dxrLuma(abs(max(prevFast.rgb, 0.0f) - clampedPrevMain))
                : dxrLuma(abs(newFastRgb - clampedPrevMain));
            const float noiseDeadzone = isRestirGiDiff
                ? (0.95f * max(nbStdL, prevHistStdL * 0.45f) + max(prevHistL * 0.12f, 0.006f))
                : (isDiffuse
                    ? (0.95f * stdL + max(lagAnchorL * 0.12f, 0.006f))
                    : (isRestir
                        ? (lerp(1.45f, 0.45f, restirMotionT) * stdL + max(lagAnchorL * lerp(0.18f, 0.10f, restirMotionT), 0.008f))
                        : (lerp(1.45f, 0.40f, specMotionT) * stdL + max(lagAnchorL * lerp(0.22f, 0.08f, specMotionT), 0.010f))));
            const float excessFastDiff = max(fastMainDiff - noiseDeadzone, 0.0f);
            const float lagBoost = saturate(excessFastDiff / max((isRestirGiDiff ? prevHistL : lagAnchorL) * 0.65f + 0.03f, 0.03f));
            const float baseMaxLagAlpha = isDiffuse
                ? 0.22f
                : (isRestir ? lerp(0.28f, 0.45f, restirMotionT) : lerp(0.22f, 0.40f, specMotionT));
            const float lagExp = isDiffuse
                ? invFpsScale
                : (isRestir
                    ? min(invFpsScale, 1.50f)
                    : lerp(min(invFpsScale, 1.35f), min(invFpsScale, 1.85f), specMotionT));
            const float maxLagAlpha = 1.0f - pow(max(1.0f - baseMaxLagAlpha, 0.01f), lagExp);
            const float effMainAlpha = saturate(lerp(mainAlpha, max(mainAlpha, maxLagAlpha), lagBoost * (isDiffuse ? 0.60f : (isRestir ? lerp(0.65f, 0.85f, restirMotionT) : lerp(0.55f, 0.82f, specMotionT)))));

            const float3 newMainRgb = lerp(clampedPrevMain, centerRgb, effMainAlpha);
            const float outA = isRestir ? 1.0f : saturate(lerp(prevMain.a, raw.a, isDiffuse ? mainAlpha : effMainAlpha));

            const float baseMomAlpha = isRestir ? 0.16f : 0.12f;
            const float momAlpha = max(effMainAlpha, 1.0f - pow(max(1.0f - baseMomAlpha, 0.01f), min(invFpsScale, 1.5f)));
            const float momL = (isDiffuse || isRestir) ? min(centerRawL, max(fireflyCap, isRestirGiDiff ? 0.80f : 0.18f)) : centerL;
            const float newM1 = lerp(max(prevMom.x, 0.0f), momL, momAlpha);
            const float newM2 = lerp(max(prevMom.y, 0.0f), momL * momL, momAlpha);
            // Boost variance during early disocclusion ramp so Atrous smooths freshly revealed pixels cleanly.
            const float disoccRampLen = clamp(4.0f * fpsScale, 3.0f, 6.0f);
            const float disoccVarBoost = (newLen < disoccRampLen) ? (varSpatialL * saturate((disoccRampLen - newLen) * (1.40f / disoccRampLen))) : 0.0f;

            outMain = float4(newMainRgb, outA);
            outFast = float4(newFastRgb, newLen);
            outMom  = float2(newM1, max(newM2, newM1 * newM1) + disoccVarBoost);
        }
    }
)") + std::string(R"(
    uOut0[px] = outMain;
    uOutFastHist[px] = outFast;
    uOutMoments[px] = outMom;

    const float outLuma = dxrLuma(outMain.rgb);
    const float outVar = max(outMom.y - outMom.x * outMom.x, 0.0f);
    const float outLen = clamp(outFast.a, 1.0f, 48.0f);
    const float restirZeroLen = clamp(4.0f * fpsScale, 3.0f, 6.0f);
    const float diffConvergedLen = clamp(24.0f * fpsScale, 16.0f, 36.0f);
    const float specNarrowLen = clamp(3.0f * fpsScale, 2.0f, 5.0f);
    if (isRestir)
    {
        if (outLuma <= 1e-5f && nbMeanL <= 1e-5f && outMom.x <= 1e-5f &&
            varSpatialL <= 1e-8f && outVar <= 1e-8f && outLen >= restirZeroLen)
        {
            localTileBits = 16u; // pxIsRestirZeroLit (settled zero-energy neighborhood)
        }
        else
        {
            localTileBits = 7u; // pxHasNonZero | pxNeedsFilter | pxNeedsWide
        }
    }
    else if (isDiffuse)
    {
        // Keep diffuse GI tiles in TILE_WIDE until temporal/spatial/chroma variance is
        // strictly converged so panning indoor walls never develop low-frequency blotches.
        const float maxStdRgb = max(stdCol.r, max(stdCol.g, stdCol.b));
        const bool diffConverged =
            (outLen >= diffConvergedLen) &&
            (sqrt(outVar) <= outMom.x * 0.005f) &&
            (sqrt(varSpatialL) <= meanL * 0.005f) &&
            (maxStdRgb <= max(meanL * 0.008f, 1e-5f));
        localTileBits = diffConverged ? 3u : 7u;
    }
    else
    {
        // Keep stochastic glossy PBR surfaces (0.08 < rough <= 0.12) in TILE_WIDE until temporal
        // variance has genuinely converged so 1-spp GGX shine on photo glass/metal never boils.
        const float specRelStd = sqrt(outVar) / max(outMom.x, 0.02f);
        const bool specNarrow = isRefl && (rough <= 0.12f) && (outLen >= max(specNarrowLen, 8.0f)) && (specRelStd <= 0.12f);
        localTileBits = specNarrow ? 3u : 7u;
    }
    } // end if (runAccum)

    if (localTileBits != 0u)
    {
        InterlockedOr(sTemporalTileMask, localTileBits);
    }
    GroupMemoryBarrierWithGroupSync();

    if (gidx == 0u && uTileListOffset > 0u)
    {
        const uint gridW = (uWidth + 7u) >> 3u;
        const uint gridH = (uHeight + 7u) >> 3u;
        if (gid.x < gridW && gid.y < gridH)
        {
            const uint m = sTemporalTileMask;
            uint tileClass = 0u;
            if ((m & 4u) != 0u)
            {
                tileClass = 3u; // TILE_WIDE
            }
            else if ((m & 2u) != 0u)
            {
                tileClass = 2u; // TILE_NARROW
            }
            else if (isRestir && (m & 16u) != 0u && (m & 8u) == 0u)
            {
                tileClass = 4u; // TILE_RESTIR_ZERO_LIT (uniform all-64 zero-lit pixels)
            }
            else if ((m & (1u | 16u | 32u)) != 0u)
            {
                tileClass = 1u; // TILE_BYPASS (mirror / RR-bypass / horizon zero-lit)
            }
            uOutTileClass[gid.xy] = tileClass;

            const uint packedTile = (gid.x & 0xFFFFu) | ((gid.y & 0xFFFFu) << 16u);
            if (uTileChannelIdx == 0u)
            {
                if (tileClass == 3u)
                {
                    dxrDenoiseAppendTile(0u, packedTile); // SPEC_ACTIVE
                    dxrDenoiseAppendTile(1u, packedTile); // SPEC_WIDE
                }
                else if (tileClass == 2u)
                {
                    dxrDenoiseAppendTile(0u, packedTile); // SPEC_ACTIVE
                    dxrDenoiseAppendTile(3u, packedTile); // SPEC_NARROW
                }
                else if (tileClass == 1u)
                {
                    dxrDenoiseAppendTile(2u, packedTile); // SPEC_BYPASS
                }
                else
                {
                    dxrDenoiseAppendTile(4u, packedTile); // SPEC_ZERO
                }
            }
            else if (uTileChannelIdx == 1u)
            {
                if (tileClass == 3u)
                {
                    dxrDenoiseAppendTile(5u, packedTile); // DIFF_ACTIVE
                    dxrDenoiseAppendTile(6u, packedTile); // DIFF_WIDE
                }
                else if (tileClass == 2u)
                {
                    dxrDenoiseAppendTile(5u, packedTile); // DIFF_ACTIVE
                    dxrDenoiseAppendTile(7u, packedTile); // DIFF_NARROW
                }
                else
                {
                    dxrDenoiseAppendTile(8u, packedTile); // DIFF_ZERO
                }
            }
            else
            {
                if (tileClass >= 2u && tileClass != 4u)
                {
                    dxrDenoiseAppendTile(9u, packedTile); // RESTIR_ACTIVE
                }
                else if (tileClass == 1u || tileClass == 4u)
                {
                    dxrDenoiseAppendTile(10u, packedTile); // RESTIR_BYPASS_OR_ZEROLIT
                }
                else
                {
                    dxrDenoiseAppendTile(11u, packedTile); // RESTIR_ZERO
                }
            }
        }
    }
}
)") + std::string(R"(
[numthreads(8, 8, 1)]
void CSDxrDenoiseFastCopyMain(
    uint3 gid  : SV_GroupID,
    uint3 gtid : SV_GroupThreadID)
{
    const uint packedTile = tTileList[uTileListOffset + gid.x];
    const int2 tileCoord = int2(packedTile & 0xFFFFu, packedTile >> 16u);
    const int2 px = tileCoord * 8 + int2(gtid.xy);
    if (px.x >= int(uWidth) || px.y >= int(uHeight))
    {
        return;
    }

    const bool rrBypassSpecular    = ((uPad0 & 1u) != 0u);
    const bool isDiffuse           = ((uPad0 & 4u) != 0u);
    const bool hasGuide            = ((uPad0 & 8u) != 0u);
    const bool remodulateOut       = ((uPad0 & 16u) != 0u);
    const bool isRestir            = ((uPad0 & 64u) != 0u);
    const bool hasRestirSpecGuide  = isRestir && ((uPad0 & 128u) != 0u);
    const bool specOnlyBuf         = ((uPad0 & 256u) != 0u);
    const float reflAlphaCut       = specOnlyBuf ? 0.005f : 0.05f;

    const uint tileClass = tTileClass.Load(int3(tileCoord, 0));
    if (tileClass == 0u)
    {
        uOut0[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
        return;
    }
    if (tileClass == 4u)
    {
        uOut0[px] = float4(0.0f, 0.0f, 0.0f, 1.0f);
        if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
        return;
    }
    const float4 center = dxrSanitizeColor(tSrc0.Load(int3(px, 0)));
    if (tileClass == 1u)
    {
        uOut0[px] = center;
        if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
        return;
    }

    // TILE_NARROW (tileClass == 2u): copy + optional remodulate / variance forward without wide filter taps.
    const float linZ = tDepth0.Load(int3(px, 0));
    if (linZ > 5e5f)
    {
        uOut0[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
        return;
    }
    const float4 gbuf = tThinGBuf.Load(int3(px, 0));
    const float rough = saturate(gbuf.b);
    if (isDiffuse)
    {
        if (center.a <= 0.01f)
        {
            uOut0[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
            if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
            return;
        }
    }
    else if (isRestir)
    {
        if (center.a <= 0.5f)
        {
            uOut0[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
            if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
            return;
        }
    }
    else
    {
        const float bypassRigTagA = (rough <= 0.08f && !rrBypassSpecular && hasGuide && saturate(gbuf.a) < 0.20f)
            ? tGuide.Load(int3(px, 0)).a
            : 1.0f;
        const bool allowSharpBypassA = rrBypassSpecular ||
            (rough <= 0.08f && !(bypassRigTagA > 0.10f && bypassRigTagA < 0.875f));
        if (center.a < 0.0f || (center.a >= reflAlphaCut && allowSharpBypassA))
        {
            uOut0[px] = center;
            if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
            return;
        }
        if ((specOnlyBuf && center.a < reflAlphaCut) ||
            (center.a < 0.01f && dot(max(center.rgb, 0.0f), float3(1.0f, 1.0f, 1.0f)) <= 1e-6f))
        {
            uOut0[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
            if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
            return;
        }
    }

    const bool isRefl = (!isDiffuse && !isRestir && center.a >= reflAlphaCut);
    float3 outRgb = max(center.rgb, 0.0f);
    if (remodulateOut)
    {
        if (isRestir)
        {
            outRgb *= dxrRestirGuideRgb(px, rough, hasGuide, hasRestirSpecGuide);
        }
        else if (hasGuide)
        {
            const float3 guideRgb = max(tGuide.Load(int3(px, 0)).rgb, float3(0.0f, 0.0f, 0.0f));
            if (isDiffuse)
            {
                outRgb *= guideRgb;
            }
            else if (isRefl)
            {
                outRgb *= max(guideRgb, float3(0.04f, 0.04f, 0.04f));
            }
        }
    }
    const float outA = isRestir ? 1.0f : saturate(center.a);
    uOut0[px] = float4(outRgb, outA);
    if (!remodulateOut)
    {
        const float2 cm = tPrevMoments.Load(int3(px, 0));
        const float cv = (uStepSize <= 1u) ? max(cm.y - cm.x * cm.x, 0.0f) : max(cm.x, 0.0f);
        uOutMoments[px] = float2(isfinite(cv) ? cv : 0.0f, 0.0f);
    }
}
)") + std::string(R"(
[numthreads(8, 8, 1)]
void CSDxrDenoiseAtrousMain(
    uint3 dtid : SV_DispatchThreadID,
    uint3 gid  : SV_GroupID,
    uint3 gtid : SV_GroupThreadID)
{
    const bool indirectTileMode = ((uPad0 & 512u) != 0u);
    int2 px = int2(dtid.xy);
    if (indirectTileMode)
    {
        const uint packedTile = tTileList[uTileListOffset + gid.x];
        px = int2(packedTile & 0xFFFFu, packedTile >> 16u) * 8 + int2(gtid.xy);
    }
    if (px.x >= int(uWidth) || px.y >= int(uHeight))
    {
        return;
    }

    const int2 maxCoord = int2(max(int(uWidth) - 1, 0), max(int(uHeight) - 1, 0));
    const bool rrBypassSpecular    = ((uPad0 & 1u) != 0u);
    const bool isDiffuse           = ((uPad0 & 4u) != 0u);
    const bool hasGuide            = ((uPad0 & 8u) != 0u);
    const bool remodulateOut       = ((uPad0 & 16u) != 0u);
    const bool isRestir            = ((uPad0 & 64u) != 0u);
    const bool hasRestirSpecGuide  = isRestir && ((uPad0 & 128u) != 0u);
    const bool specOnlyBuf         = ((uPad0 & 256u) != 0u);
    const float reflAlphaCut       = specOnlyBuf ? 0.005f : 0.05f;

    const float linZ = tDepth0.Load(int3(px, 0));
    const float4 center = dxrSanitizeColor(tSrc0.Load(int3(px, 0)));
    const float4 gbuf = tThinGBuf.Load(int3(px, 0));
    const float rough = saturate(gbuf.b);

    if (linZ > 5e5f)
    {
        uOut0[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
        return;
    }

    if (isDiffuse)
    {
        if (center.a <= 0.01f)
        {
            uOut0[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
            if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
            return;
        }
    }
    else if (isRestir)
    {
        if (center.a <= 0.5f)
        {
            uOut0[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
            if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
            return;
        }
    }
    else
    {
        const float bypassRigTagA = (rough <= 0.08f && !rrBypassSpecular && hasGuide && saturate(gbuf.a) < 0.20f)
            ? tGuide.Load(int3(px, 0)).a
            : 1.0f;
        const bool allowSharpBypassA = rrBypassSpecular ||
            (rough <= 0.08f && !(bypassRigTagA > 0.10f && bypassRigTagA < 0.875f));
        if (center.a < 0.0f || (center.a >= reflAlphaCut && allowSharpBypassA))
        {
            uOut0[px] = center;
            if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
            return;
        }
        if ((specOnlyBuf && center.a < reflAlphaCut) ||
            (center.a < 0.01f && dot(max(center.rgb, 0.0f), float3(1.0f, 1.0f, 1.0f)) <= 1e-6f))
        {
            uOut0[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
            if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
            return;
        }
    }

    const bool isRefl = (!isDiffuse && !isRestir && center.a >= reflAlphaCut);
    const float histLen = clamp(tPrevFastHist.Load(int3(px, 0)).a, 1.0f, 32.0f);
    const float disoccRelax = 1.0f - saturate((histLen - 1.0f) * 0.50f);
    const float centerLuma = dxrLuma(center.rgb);

    // 3x3 Gaussian variance pre-filter on step<4; for step>=4 variance was already filtered
    // through two 5x5 LDS Atrous passes (13x13+ support), so a single Load avoids 8 redundant VRAM taps/pass.
    const bool fromMoments = (uStepSize <= 1u);
    float gaussVar = 0.0f;
    if (uStepSize >= 4u)
    {
        const float v0 = max(tPrevMoments.Load(int3(px, 0)).x, 0.0f);
        gaussVar = isfinite(v0) ? v0 : 0.0f;
    }
    else
    {
        float gaussVarW = 0.0f;
        const float gk[3] = { 0.25f, 0.5f, 0.25f };
        [unroll]
        for (int vy = -1; vy <= 1; ++vy)
        {
            [unroll]
            for (int vx = -1; vx <= 1; ++vx)
            {
                const int2 vp = clamp(px + int2(vx, vy), int2(0, 0), maxCoord);
                const float2 vm = tPrevMoments.Load(int3(vp, 0));
                const float v = fromMoments ? max(vm.y - vm.x * vm.x, 0.0f) : max(vm.x, 0.0f);
                const float gw = gk[vx + 1] * gk[vy + 1];
                gaussVar += (isfinite(v) ? v : 0.0f) * gw;
                gaussVarW += gw;
            }
        }
        gaussVar = (gaussVarW > 1e-5f) ? (gaussVar / gaussVarW) : 0.0f;
    }

    // ReBLUR Fast Path A: Shiny settled surfaces on wide step>=4 passes bypass the Atrous neighbor loop
    // only once temporal variance has genuinely converged (prevents pulsing 1-spp GGX blotches on glossy PBR).
    if (isRefl && uStepSize >= 4u && rough <= 0.12f && disoccRelax <= 0.01f &&
        sqrt(max(gaussVar, 0.0f)) <= max(centerLuma * 0.12f, 0.008f))
    {
        float3 fastRgb = max(center.rgb, 0.0f);
        if (remodulateOut && hasGuide)
        {
            const float3 guideRgb = max(tGuide.Load(int3(px, 0)).rgb, float3(0.0f, 0.0f, 0.0f));
            fastRgb *= max(guideRgb, float3(0.04f, 0.04f, 0.04f));
        }
        uOut0[px] = float4(fastRgb, saturate(center.a));
        if (!remodulateOut) { uOutMoments[px] = float2(gaussVar, 0.0f); }
        return;
    }

    // ReBLUR Fast Path B: Settled zero-energy ReSTIR pixels (outdoors or far from local lights)
    // have zero center energy and zero neighborhood variance -> skip the entire Atrous filter loop!
    if (isRestir && centerLuma <= 1e-5f && gaussVar <= 1e-8f && histLen >= 4.0f)
    {
        uOut0[px] = float4(0.0f, 0.0f, 0.0f, 1.0f);
        if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
        return;
    }

    const float3 worldN = dxrDenoiseDecodeNormal(gbuf.xy);
    const float2 uv = (float2(px) + 0.5f) * float2(uInvWidth, uInvHeight);
    float3 centerPos, centerRayDir, dPosDxPerZ, dPosDyPerZ;
    dxrDenoiseRayBasisFromLinZ(uv, linZ, centerPos, centerRayDir, dPosDxPerZ, dPosDyPerZ);
    const float3 viewDir = normalize(-centerPos + float3(0.0f, 0.0f, 1e-6f));
    const float ndotv = saturate(abs(dot(worldN, viewDir)));
    float3 planeN = worldN;
    if (isDiffuse)
    {
        const float zL = tDepth0.Load(int3(clamp(px + int2(-1, 0), int2(0, 0), maxCoord), 0));
        const float zR = tDepth0.Load(int3(clamp(px + int2( 1, 0), int2(0, 0), maxCoord), 0));
        const float zU = tDepth0.Load(int3(clamp(px + int2( 0,-1), int2(0, 0), maxCoord), 0));
        const float zD = tDepth0.Load(int3(clamp(px + int2( 0, 1), int2(0, 0), maxCoord), 0));
        planeN = dxrDiffuseGeomPlaneNormal(worldN, linZ, centerPos, centerRayDir, dPosDxPerZ, dPosDyPerZ, zL, zR, zU, zD);
    }
    const float ndotvPlane = saturate(abs(dot(planeN, viewDir)));
    const float nDotRay = dot(centerRayDir, planeN);
    const float nDotDx = dot(dPosDxPerZ, planeN);
    const float nDotDy = dot(dPosDyPerZ, planeN);
    const float nDotCenter = nDotRay * linZ;

    const float varBoost = lerp(2.4f, 1.0f, saturate((histLen - 1.0f) * 0.25f));
    const float baseSpecPhi = lerp(2.15f, 2.85f, saturate(rough * 2.2f));
    const float restirSharpSpec = isRestir ? (1.0f - smoothstep(0.03f, 0.08f, rough)) : 0.0f;
    const float phiLuma = isDiffuse
        ? 8.0f
        : (isRestir ? lerp(3.6f, 0.90f, restirSharpSpec) : lerp(baseSpecPhi, baseSpecPhi * 1.45f, disoccRelax));
    const float sigmaLumaFloor = isDiffuse
        ? max(centerLuma * 2.50f, 0.25f)
        : (isRestir ? max(centerLuma * lerp(0.24f, 0.06f, restirSharpSpec), lerp(0.016f, 0.006f, restirSharpSpec)) : max(centerLuma * 0.22f, 0.012f));
    const float sigmaLuma = phiLuma * sqrt(max(gaussVar * varBoost, 0.0f)) + sigmaLumaFloor;

    // ReBLUR contact-hardening, disocclusion bootstrap, and lobe-anisotropic footprint for specular reflections.
    float specKernelAtten = 1.0f;
    float2 anisoAxis = float2(1.0f, 0.0f);
    float anisoStrength = 0.0f;
    if (isRefl)
    {
        bool hdOk = false;
        const float hitDist = dxrLoadLinearHitDist(px, hdOk);
        const float hitFactor = hdOk ? saturate(hitDist / max(linZ + hitDist, 0.15f)) : 0.55f;
        const float specNoiseNeed = saturate(sqrt(max(gaussVar, 0.0f)) / max(centerLuma * 0.35f + 0.015f, 0.015f));
        const float convTighten = lerp(1.0f, lerp(0.56f, 0.92f, specNoiseNeed), saturate((histLen - 6.0f) * (1.0f / 18.0f)));
        // Contact reflections (hitDist -> 0) and temporally converged low-roughness PBR floors stay sharp;
        // keep stochastic glossy PBR (rough > 0.08) sufficiently supported while variance is still non-zero.
        specKernelAtten = lerp(lerp(0.16f, 0.55f, specNoiseNeed), 1.0f, saturate((rough - 0.07f) * (0.55f + 1.45f * hitFactor))) * convTighten;
        if (uStepSize >= 4u)
        {
            const float wideStepGate = lerp(smoothstep(0.08f, 0.24f, rough), 1.0f, max(disoccRelax, specNoiseNeed * 0.75f));
            specKernelAtten *= wideStepGate;
        }
        specKernelAtten = lerp(specKernelAtten, max(specKernelAtten, 0.75f), disoccRelax);
        // ReBLUR Fast Path C: Near-zero specular kernel support (sharp contact reflections) -> bypass loop!
        if (specKernelAtten <= 0.015f)
        {
            float3 fastRgb = max(center.rgb, 0.0f);
            if (remodulateOut && hasGuide)
            {
                const float3 guideRgb = max(tGuide.Load(int3(px, 0)).rgb, float3(0.0f, 0.0f, 0.0f));
                fastRgb *= max(guideRgb, float3(0.04f, 0.04f, 0.04f));
            }
            uOut0[px] = float4(fastRgb, saturate(center.a));
            if (!remodulateOut) { uOutMoments[px] = float2(gaussVar, 0.0f); }
            return;
        }
        // Exact screen-space grazing normal projection (nDotDx, nDotDy) aligns with the elongated
        // grazing GGX reflection streak (screen-vertical on horizontal floors): filter along anisoAxis
        // and compress perpendicular to it (1 - alignN^2) so vertical poles/frames stay razor-sharp.
        const float2 nScreenProj = float2(nDotDx, nDotDy);
        const float nProjLenSq = dot(nScreenProj, nScreenProj);
        if (nProjLenSq > 1e-10f)
        {
            anisoAxis = nScreenProj * rsqrt(nProjLenSq);
            anisoStrength = (1.0f - ndotv) * (1.0f - smoothstep(0.15f, 0.60f, rough)) * 0.78f;
        }
    }

    const int stepPx = int(max(uStepSize, 1u));
    // Soft distance ceiling prevents distant trees/foliage/fences (> 25 m) from blurring across large jumps.
    // For Diffuse GI, planeDist uses the depth-derived geometric plane normal (0 bump tilt), so a tight
    // Gaussian planeSigma stays independent of stepPx (razor-sharp 5cm window frames at step=32 while flat
    // normal-mapped walls & grazing ceilings filter freely with zero raw-dZ grazing penalty).
    const float distZCap = linZ * rcp(1.0f + linZ * 0.045f);
    const float diffGrazingPlaneScale = lerp(1.0f, 2.2f, saturate((1.0f - ndotvPlane) * 1.5f));
    const float diffPlaneSigma = clamp(distZCap * 0.014f * diffGrazingPlaneScale, 0.015f, 0.14f);
    const float planeDenom = isDiffuse
        ? diffPlaneSigma
        : min(max(distZCap * 0.014f * min(float(stepPx), 6.0f), 0.015f), 0.75f);
    const float invNdvDiff = clamp(rcp(max(ndotvPlane, 0.10f)), 1.0f, 10.0f);
    const float maxDepthJump = isDiffuse
        ? max(distZCap * 0.22f * invNdvDiff, 0.25f * invNdvDiff)
        : max(distZCap * 0.055f, 0.06f);
    const float depthContDenom = max(distZCap * 0.035f, 0.04f);
    const float normPow = isRestir ? lerp(14.0f, 96.0f, restirSharpSpec) : lerp(28.0f, 12.0f, smoothstep(0.08f, 0.40f, rough));
    const float roughSigma = lerp(0.05f, 0.14f, saturate(rough * 2.5f));
    const float k5[5] = { 0.0625f, 0.25f, 0.375f, 0.25f, 0.0625f };
    const float k3[3] = { 0.25f, 0.5f, 0.25f };
    // Steps 1 and 2 already run full 5x5 in LDS ([-6, +6] continuous radius 6 > step 4), so 3x3 (9 taps vs 25)
    // on steps 4, 8, 16, 32 maintains exact hole-free 133x133 B-spline coverage (~97.3% identical Gaussian width)
    // while cutting uncached VRAM/L2 texture fetches on wide strides by 2.78x.
    const bool useFast3x3 = (isRefl && uStepSize >= 4u);
    const bool useWideFast3x3 = useFast3x3 || (isDiffuse && uStepSize >= 4u);

    float3 sumRgb = float3(0.0f, 0.0f, 0.0f);
    float  sumA   = 0.0f;
    float  sumW   = 0.0f;
    float  sumVarW2 = 0.0f;
)") + std::string(R"(
    if (useWideFast3x3)
    {
        [unroll]
        for (int dy = -1; dy <= 1; ++dy)
        {
            const float ky = k3[dy + 1];
            [unroll]
            for (int dx = -1; dx <= 1; ++dx)
            {
                const bool isCenterTap = (dx == 0 && dy == 0);
                const int2 nbPx = isCenterTap ? px : clamp(px + int2(dx, dy) * stepPx, int2(0, 0), maxCoord);
                if (!isCenterTap && indirectTileMode && tTileClass.Load(int3(nbPx >> 3, 0)) == 0u)
                {
                    continue;
                }
                const float nbLinZ = isCenterTap ? linZ : tDepth0.Load(int3(nbPx, 0));
                if (!isCenterTap && (nbLinZ > 5e5f || abs(nbLinZ - linZ) > maxDepthJump))
                {
                    continue;
                }
                float depthExpArg = 0.0f;
                if (!isCenterTap)
                {
                    const int2 offPx = nbPx - px;
                    const float planeDist = abs((nDotRay + nDotDx * float(offPx.x) + nDotDy * float(offPx.y)) * nbLinZ - nDotCenter);
                    const float planeRatio = planeDist / planeDenom;
                    depthExpArg = isDiffuse
                        ? (planeRatio * planeRatio)
                        : (planeRatio + abs(nbLinZ - linZ) / depthContDenom);
                    // Non-center k3*ky <= 0.125 -> 0.125 * exp(-12.5) = 4.66e-7 < 1e-6f; early-out is bit-exact
                    // while skipping uncached wide-stride tSrc0 (16B) and tThinGBuf (8B) loads on cross-plane taps.
                    if (depthExpArg > 12.5f) { continue; }
                }
                const float4 nb = isCenterTap ? center : dxrSanitizeColor(tSrc0.Load(int3(nbPx, 0)));
                if (!isCenterTap)
                {
                    if (isDiffuse)
                    {
                        if (nb.a <= 0.01f) { continue; }
                    }
                    else if (isRestir)
                    {
                        if (nb.a <= 0.5f) { continue; }
                    }
                    else
                    {
                        if (nb.a < 0.0f) { continue; }
                        const bool nbMatch = isRefl ? (nb.a >= reflAlphaCut) : (nb.a >= 0.0f && nb.a < reflAlphaCut);
                        if (!nbMatch) { continue; }
                    }
                }

                float w = k3[dx + 1] * ky;
                if (!isCenterTap)
                {
                    const float nbLuma = dxrLuma(nb.rgb);
                    const float lumaDiff = abs(nbLuma - centerLuma);
                    const float lumaExpArg = lumaDiff / sigmaLuma;
                    if (lumaDiff > sigmaLuma * 6.5f || (lumaExpArg + depthExpArg) > 12.5f) { continue; }

                    const float4 nbGbuf = tThinGBuf.Load(int3(nbPx, 0));
                    const float3 nbN = dxrDenoiseDecodeNormal(nbGbuf.xy);
                    const float nbRough = saturate(nbGbuf.b);

                    const float roughExpArg = isRefl
                        ? (abs(nbRough - rough) / roughSigma)
                        : (isRestir ? (abs(nbRough - rough) / 0.14f) : 0.0f);
                    const float wExp = exp(-(lumaExpArg + depthExpArg + roughExpArg));
                    const float wNorm = isDiffuse
                        ? dxrDiffuseNormalWeight(saturate(dot(nbN, worldN)))
                        : pow(saturate(dot(nbN, worldN)), normPow);

                    float wAniso = 1.0f;
                    if (isRefl && anisoStrength > 0.01f)
                    {
                        const float2 dir2 = normalize(float2(float(dx), float(dy)));
                        const float alignN = abs(dot(dir2, anisoAxis));
                        const float perpSq = saturate(1.0f - alignN * alignN);
                        wAniso = lerp(1.0f, 1.0f - anisoStrength, perpSq);
                    }

                    w *= (isRefl ? specKernelAtten : 1.0f) * wAniso * wExp * wNorm;
                }

                if (w > 1e-6f)
                {
                    sumRgb += max(nb.rgb, 0.0f) * w;
                    sumA += saturate(nb.a) * w;
                    sumW += w;
                    if (!remodulateOut)
                    {
                        const float2 nbM = tPrevMoments.Load(int3(nbPx, 0));
                        const float nbV = fromMoments ? max(nbM.y - nbM.x * nbM.x, 0.0f) : max(nbM.x, 0.0f);
                        sumVarW2 += (isfinite(nbV) ? nbV : 0.0f) * (w * w);
                    }
                }
            }
        }
    }
    else
    {
        [unroll]
        for (int dy = -2; dy <= 2; ++dy)
        {
            const float ky = k5[dy + 2];
            [unroll]
            for (int dx = -2; dx <= 2; ++dx)
            {
                const bool isCenterTap = (dx == 0 && dy == 0);
                const int2 nbPx = isCenterTap ? px : clamp(px + int2(dx, dy) * stepPx, int2(0, 0), maxCoord);
                if (!isCenterTap && indirectTileMode && tTileClass.Load(int3(nbPx >> 3, 0)) == 0u)
                {
                    continue;
                }
                const float nbLinZ = isCenterTap ? linZ : tDepth0.Load(int3(nbPx, 0));
                if (!isCenterTap && (nbLinZ > 5e5f || abs(nbLinZ - linZ) > maxDepthJump))
                {
                    continue;
                }
                float depthExpArg = 0.0f;
                if (!isCenterTap)
                {
                    const int2 offPx = nbPx - px;
                    const float planeDist = abs((nDotRay + nDotDx * float(offPx.x) + nDotDy * float(offPx.y)) * nbLinZ - nDotCenter);
                    const float planeRatio = planeDist / planeDenom;
                    depthExpArg = isDiffuse
                        ? (planeRatio * planeRatio)
                        : (planeRatio + abs(nbLinZ - linZ) / depthContDenom);
                    if (depthExpArg > 12.5f) { continue; }
                }
                const float4 nb = isCenterTap ? center : dxrSanitizeColor(tSrc0.Load(int3(nbPx, 0)));
                if (!isCenterTap)
                {
                    if (isDiffuse)
                    {
                        if (nb.a <= 0.01f) { continue; }
                    }
                    else if (isRestir)
                    {
                        if (nb.a <= 0.5f) { continue; }
                    }
                    else
                    {
                        if (nb.a < 0.0f) { continue; }
                        const bool nbMatch = isRefl ? (nb.a >= reflAlphaCut) : (nb.a >= 0.0f && nb.a < reflAlphaCut);
                        if (!nbMatch) { continue; }
                    }
                }

                float w = k5[dx + 2] * ky;
                if (!isCenterTap)
                {
                    const float nbLuma = dxrLuma(nb.rgb);
                    const float lumaDiff = abs(nbLuma - centerLuma);
                    const float lumaExpArg = lumaDiff / sigmaLuma;
                    if (lumaDiff > sigmaLuma * 6.5f || (lumaExpArg + depthExpArg) > 12.5f) { continue; }

                    const float4 nbGbuf = tThinGBuf.Load(int3(nbPx, 0));
                    const float3 nbN = dxrDenoiseDecodeNormal(nbGbuf.xy);
                    const float nbRough = saturate(nbGbuf.b);

                    const float roughExpArg = isRefl
                        ? (abs(nbRough - rough) / roughSigma)
                        : (isRestir ? (abs(nbRough - rough) / 0.14f) : 0.0f);
                    const float wExp = exp(-(lumaExpArg + depthExpArg + roughExpArg));
                    const float wNorm = isDiffuse
                        ? dxrDiffuseNormalWeight(saturate(dot(nbN, worldN)))
                        : pow(saturate(dot(nbN, worldN)), normPow);

                    float wAniso = 1.0f;
                    if (isRefl && anisoStrength > 0.01f)
                    {
                        const float2 dir2 = normalize(float2(float(dx), float(dy)));
                        const float alignN = abs(dot(dir2, anisoAxis));
                        const float perpSq = saturate(1.0f - alignN * alignN);
                        wAniso = lerp(1.0f, 1.0f - anisoStrength, perpSq);
                    }

                    w *= (isRefl ? specKernelAtten : 1.0f) * wAniso * wExp * wNorm;
                }

                if (w > 1e-6f)
                {
                    sumRgb += max(nb.rgb, 0.0f) * w;
                    sumA += saturate(nb.a) * w;
                    sumW += w;
                    if (!remodulateOut)
                    {
                        const float2 nbM = tPrevMoments.Load(int3(nbPx, 0));
                        const float nbV = fromMoments ? max(nbM.y - nbM.x * nbM.x, 0.0f) : max(nbM.x, 0.0f);
                        sumVarW2 += (isfinite(nbV) ? nbV : 0.0f) * (w * w);
                    }
                }
            }
        }
    }

    float3 outRgb = (sumW > 1e-5f) ? (sumRgb / sumW) : max(center.rgb, 0.0f);
    const float outA = isRestir
        ? 1.0f
        : ((isRefl || isDiffuse) ? ((sumW > 1e-5f) ? saturate(sumA / sumW) : saturate(center.a)) : saturate(center.a));

    if (remodulateOut)
    {
        if (isRestir)
        {
            outRgb *= dxrRestirGuideRgb(px, rough, hasGuide, hasRestirSpecGuide);
        }
        else if (hasGuide)
        {
            const float3 guideRgb = max(tGuide.Load(int3(px, 0)).rgb, float3(0.0f, 0.0f, 0.0f));
            if (isDiffuse)
            {
                outRgb *= guideRgb;
            }
            else if (isRefl)
            {
                outRgb *= max(guideRgb, float3(0.04f, 0.04f, 0.04f));
            }
        }
    }

    uOut0[px] = float4(outRgb, outA);
    if (!remodulateOut)
    {
        const float outVar = (sumW > 1e-5f) ? (sumVarW2 / (sumW * sumW)) : gaussVar;
        uOutMoments[px] = float2(outVar, 0.0f);
    }
}
)") + std::string(R"(
[numthreads(8, 8, 1)]
void CSDxrDenoiseAtrousStep1LdsMain(
    uint3 gid  : SV_GroupID,
    uint3 gtid : SV_GroupThreadID,
    uint  gidx : SV_GroupIndex)
{
    const uint packedTile = tTileList[uTileListOffset + gid.x];
    const int2 tileOrigin = int2(packedTile & 0xFFFFu, packedTile >> 16u) * 8;
    const int2 maxCoord = int2(max(int(uWidth) - 1, 0), max(int(uHeight) - 1, 0));
    const int2 ldsOrigin = tileOrigin - int2(2, 2);

    // Cooperative 12x12 LDS tile load (144 texels / 64 threads = 2.25 loads/thread vs 109 uncached loads/thread).
    // Guard halo reads by tTileClass != 0u so TILE_ZERO tiles never leak stale aliased transient buffer contents.
    for (uint i = gidx; i < 144u; i += 64u)
    {
        const int2 lp = clamp(ldsOrigin + int2(int(i % 12u), int(i / 12u)), int2(0, 0), maxCoord);
        const uint ltc = tTileClass.Load(int3(lp >> 3, 0));
        const float lz = (ltc != 0u) ? tDepth0.Load(int3(lp, 0)) : 1e6f;
        sLds1LinZ[i] = lz;
        if (lz > 5e5f)
        {
            sLds1Src[i] = float4(0.0f, 0.0f, 0.0f, 0.0f);
            sLds1NormRough[i] = float4(0.0f, 0.0f, 1.0f, 1.0f);
            sLds1Var[i] = 0.0f;
        }
        else
        {
            sLds1Src[i] = dxrSanitizeColor(tSrc0.Load(int3(lp, 0)));
            const float3 lGb = tThinGBuf.Load(int3(lp, 0)).xyz;
            sLds1NormRough[i] = float4(dxrDenoiseDecodeNormal(lGb.xy), saturate(lGb.z));
            const float2 vm = tPrevMoments.Load(int3(lp, 0));
            const float v = max(vm.y - vm.x * vm.x, 0.0f);
            sLds1Var[i] = isfinite(v) ? v : 0.0f;
        }
    }
    GroupMemoryBarrierWithGroupSync();

    const int2 px = tileOrigin + int2(gtid.xy);
    if (px.x >= int(uWidth) || px.y >= int(uHeight))
    {
        return;
    }

    const bool rrBypassSpecular    = ((uPad0 & 1u) != 0u);
    const bool isDiffuse           = ((uPad0 & 4u) != 0u);
    const bool hasGuide            = ((uPad0 & 8u) != 0u);
    const bool remodulateOut       = ((uPad0 & 16u) != 0u);
    const bool isRestir            = ((uPad0 & 64u) != 0u);
    const bool hasRestirSpecGuide  = isRestir && ((uPad0 & 128u) != 0u);
    const bool specOnlyBuf         = ((uPad0 & 256u) != 0u);
    const float reflAlphaCut       = specOnlyBuf ? 0.005f : 0.05f;

    const int cx = int(gtid.x) + 2;
    const int cy = int(gtid.y) + 2;
    const uint cIdx = uint(cy * 12 + cx);
    const float linZ = sLds1LinZ[cIdx];
    const float4 center = sLds1Src[cIdx];
    const float4 centerNr = sLds1NormRough[cIdx];
    const float rough = centerNr.w;

    if (linZ > 5e5f)
    {
        uOut0[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
        return;
    }
    if (isDiffuse)
    {
        if (center.a <= 0.01f)
        {
            uOut0[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
            if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
            return;
        }
    }
    else if (isRestir)
    {
        if (center.a <= 0.5f)
        {
            uOut0[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
            if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
            return;
        }
    }
    else
    {
        const float bypassRigTag1 = (rough <= 0.08f && !rrBypassSpecular && hasGuide && saturate(tThinGBuf.Load(int3(px, 0)).a) < 0.20f)
            ? tGuide.Load(int3(px, 0)).a
            : 1.0f;
        const bool allowSharpBypass1 = rrBypassSpecular ||
            (rough <= 0.08f && !(bypassRigTag1 > 0.10f && bypassRigTag1 < 0.875f));
        if (center.a < 0.0f || (center.a >= reflAlphaCut && allowSharpBypass1))
        {
            uOut0[px] = center;
            if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
            return;
        }
        if ((specOnlyBuf && center.a < reflAlphaCut) ||
            (center.a < 0.01f && dot(max(center.rgb, 0.0f), float3(1.0f, 1.0f, 1.0f)) <= 1e-6f))
        {
            uOut0[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
            if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
            return;
        }
    }

    const bool isRefl = (!isDiffuse && !isRestir && center.a >= reflAlphaCut);
    const float histLen = clamp(tPrevFastHist.Load(int3(px, 0)).a, 1.0f, 32.0f);
    const float disoccRelax = 1.0f - saturate((histLen - 1.0f) * 0.50f);
    const float centerLuma = dxrLuma(center.rgb);

    // 3x3 Gaussian variance pre-filter straight from LDS (0 VRAM loads).
    float gaussVar = 0.0f;
    const float gk[3] = { 0.25f, 0.5f, 0.25f };
    [unroll]
    for (int vy = -1; vy <= 1; ++vy)
    {
        const int rowBase = (cy + vy) * 12 + cx;
        const float gky = gk[vy + 1];
        [unroll]
        for (int vx = -1; vx <= 1; ++vx)
        {
            gaussVar += sLds1Var[uint(rowBase + vx)] * (gk[vx + 1] * gky);
        }
    }

    if (isRestir && centerLuma <= 1e-5f && gaussVar <= 1e-8f && histLen >= 4.0f)
    {
        uOut0[px] = float4(0.0f, 0.0f, 0.0f, 1.0f);
        if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
        return;
    }

    const float3 worldN = centerNr.xyz;
    const float2 uv = (float2(px) + 0.5f) * float2(uInvWidth, uInvHeight);
    float3 centerPos, centerRayDir, dPosDxPerZ, dPosDyPerZ;
    dxrDenoiseRayBasisFromLinZ(uv, linZ, centerPos, centerRayDir, dPosDxPerZ, dPosDyPerZ);
    const float3 viewDir = normalize(-centerPos + float3(0.0f, 0.0f, 1e-6f));
    const float ndotv = saturate(abs(dot(worldN, viewDir)));
    float3 planeN = worldN;
    if (isDiffuse)
    {
        const float zL = sLds1LinZ[uint(cy * 12 + (cx - 1))];
        const float zR = sLds1LinZ[uint(cy * 12 + (cx + 1))];
        const float zU = sLds1LinZ[uint((cy - 1) * 12 + cx)];
        const float zD = sLds1LinZ[uint((cy + 1) * 12 + cx)];
        planeN = dxrDiffuseGeomPlaneNormal(worldN, linZ, centerPos, centerRayDir, dPosDxPerZ, dPosDyPerZ, zL, zR, zU, zD);
    }
    const float ndotvPlane = saturate(abs(dot(planeN, viewDir)));
    const float nDotRay = dot(centerRayDir, planeN);
    const float nDotDx = dot(dPosDxPerZ, planeN);
    const float nDotDy = dot(dPosDyPerZ, planeN);
    const float nDotCenter = nDotRay * linZ;

    const float varBoost = lerp(2.4f, 1.0f, saturate((histLen - 1.0f) * 0.25f));
    const float baseSpecPhi = lerp(2.15f, 2.85f, saturate(rough * 2.2f));
    const float restirSharpSpec = isRestir ? (1.0f - smoothstep(0.03f, 0.08f, rough)) : 0.0f;
    const float phiLuma = isDiffuse
        ? 8.0f
        : (isRestir ? lerp(3.6f, 0.90f, restirSharpSpec) : lerp(baseSpecPhi, baseSpecPhi * 1.45f, disoccRelax));
    const float sigmaLumaFloor = isDiffuse
        ? max(centerLuma * 2.50f, 0.25f)
        : (isRestir ? max(centerLuma * lerp(0.24f, 0.06f, restirSharpSpec), lerp(0.016f, 0.006f, restirSharpSpec)) : max(centerLuma * 0.22f, 0.012f));
    const float sigmaLuma = phiLuma * sqrt(max(gaussVar * varBoost, 0.0f)) + sigmaLumaFloor;

    float specKernelAtten = 1.0f;
    float2 anisoAxis = float2(1.0f, 0.0f);
    float anisoStrength = 0.0f;
    if (isRefl)
    {
        bool hdOk = false;
        const float hitDist = dxrLoadLinearHitDist(px, hdOk);
        const float hitFactor = hdOk ? saturate(hitDist / max(linZ + hitDist, 0.15f)) : 0.55f;
        const float specNoiseNeed = saturate(sqrt(max(gaussVar, 0.0f)) / max(centerLuma * 0.35f + 0.015f, 0.015f));
        const float convTighten = lerp(1.0f, lerp(0.56f, 0.92f, specNoiseNeed), saturate((histLen - 6.0f) * (1.0f / 18.0f)));
        specKernelAtten = lerp(lerp(0.16f, 0.55f, specNoiseNeed), 1.0f, saturate((rough - 0.07f) * (0.55f + 1.45f * hitFactor))) * convTighten;
        specKernelAtten = lerp(specKernelAtten, max(specKernelAtten, 0.75f), disoccRelax);
        if (specKernelAtten <= 0.015f)
        {
            float3 fastRgb = max(center.rgb, 0.0f);
            if (remodulateOut && hasGuide)
            {
                const float3 guideRgb = max(tGuide.Load(int3(px, 0)).rgb, float3(0.0f, 0.0f, 0.0f));
                fastRgb *= max(guideRgb, float3(0.04f, 0.04f, 0.04f));
            }
            uOut0[px] = float4(fastRgb, saturate(center.a));
            if (!remodulateOut) { uOutMoments[px] = float2(gaussVar, 0.0f); }
            return;
        }
        const float2 nScreenProj = float2(nDotDx, nDotDy);
        const float nProjLenSq = dot(nScreenProj, nScreenProj);
        if (nProjLenSq > 1e-10f)
        {
            anisoAxis = nScreenProj * rsqrt(nProjLenSq);
            anisoStrength = (1.0f - ndotv) * (1.0f - smoothstep(0.15f, 0.60f, rough)) * 0.78f;
        }
    }

    const float distZCap = linZ * rcp(1.0f + linZ * 0.045f);
    const float diffGrazingPlaneScale = lerp(1.0f, 2.2f, saturate((1.0f - ndotvPlane) * 1.5f));
    const float diffPlaneSigma = clamp(distZCap * 0.014f * diffGrazingPlaneScale, 0.015f, 0.14f);
    const float planeDenom = isDiffuse
        ? diffPlaneSigma
        : min(max(distZCap * 0.014f, 0.015f), 0.75f);
    const float invNdvDiff = clamp(rcp(max(ndotvPlane, 0.10f)), 1.0f, 10.0f);
    const float maxDepthJump = isDiffuse
        ? max(distZCap * 0.22f * invNdvDiff, 0.25f * invNdvDiff)
        : max(distZCap * 0.055f, 0.06f);
    const float depthContDenom = max(distZCap * 0.035f, 0.04f);
    const float normPow = isRestir ? lerp(14.0f, 96.0f, restirSharpSpec) : lerp(28.0f, 12.0f, smoothstep(0.08f, 0.40f, rough));
    const float roughSigma = lerp(0.05f, 0.14f, saturate(rough * 2.5f));
    const float k5[5] = { 0.0625f, 0.25f, 0.375f, 0.25f, 0.0625f };

    float3 sumRgb = float3(0.0f, 0.0f, 0.0f);
    float  sumA   = 0.0f;
    float  sumW   = 0.0f;
    float  sumVarW2 = 0.0f;

    [unroll]
    for (int dy = -2; dy <= 2; ++dy)
    {
        const float ky = k5[dy + 2];
        const int rowBase = (cy + dy) * 12 + cx;
        [unroll]
        for (int dx = -2; dx <= 2; ++dx)
        {
            const bool isCenterTap = (dx == 0 && dy == 0);
            const uint nbIdx = uint(rowBase + dx);
            const float nbLinZ = sLds1LinZ[nbIdx];
            if (!isCenterTap && (nbLinZ > 5e5f || abs(nbLinZ - linZ) > maxDepthJump))
            {
                continue;
            }
            float depthExpArg = 0.0f;
            if (!isCenterTap)
            {
                const int2 nbPx = clamp(px + int2(dx, dy), int2(0, 0), maxCoord);
                const int2 offPx = nbPx - px;
                const float planeDist = abs((nDotRay + nDotDx * float(offPx.x) + nDotDy * float(offPx.y)) * nbLinZ - nDotCenter);
                depthExpArg = planeDist / planeDenom + abs(nbLinZ - linZ) / depthContDenom;
                if (depthExpArg > 12.5f) { continue; }
            }
            const float4 nb = sLds1Src[nbIdx];
            if (!isCenterTap)
            {
                if (isDiffuse)
                {
                    if (nb.a <= 0.01f) { continue; }
                }
                else if (isRestir)
                {
                    if (nb.a <= 0.5f) { continue; }
                }
                else
                {
                    if (nb.a < 0.0f) { continue; }
                    const bool nbMatch = isRefl ? (nb.a >= reflAlphaCut) : (nb.a >= 0.0f && nb.a < reflAlphaCut);
                    if (!nbMatch) { continue; }
                }
            }

            float w = k5[dx + 2] * ky;
            if (!isCenterTap)
            {
                const float nbLuma = dxrLuma(nb.rgb);
                const float lumaDiff = abs(nbLuma - centerLuma);
                const float lumaExpArg = lumaDiff / sigmaLuma;
                if (lumaDiff > sigmaLuma * 6.5f || (lumaExpArg + depthExpArg) > 12.5f) { continue; }

                const float4 nbNr = sLds1NormRough[nbIdx];
                const float3 nbN = nbNr.xyz;
                const float nbRough = nbNr.w;

                const float roughExpArg = isRefl
                    ? (abs(nbRough - rough) / roughSigma)
                    : (isRestir ? (abs(nbRough - rough) / 0.14f) : 0.0f);
                const float wExp = exp(-(lumaExpArg + depthExpArg + roughExpArg));
                const float wNorm = pow(saturate(dot(nbN, worldN)), normPow);

                float wAniso = 1.0f;
                if (isRefl && anisoStrength > 0.01f)
                {
                    const float2 dir2 = normalize(float2(float(dx), float(dy)));
                    const float alignN = abs(dot(dir2, anisoAxis));
                    const float perpSq = saturate(1.0f - alignN * alignN);
                    wAniso = lerp(1.0f, 1.0f - anisoStrength, perpSq);
                }

                w *= (isRefl ? specKernelAtten : 1.0f) * wAniso * wExp * wNorm;
            }

            if (w > 1e-6f)
            {
                sumRgb += max(nb.rgb, 0.0f) * w;
                sumA += saturate(nb.a) * w;
                sumW += w;
                if (!remodulateOut)
                {
                    sumVarW2 += sLds1Var[nbIdx] * (w * w);
                }
            }
        }
    }

    float3 outRgb = (sumW > 1e-5f) ? (sumRgb / sumW) : max(center.rgb, 0.0f);
    const float outA = isRestir
        ? 1.0f
        : ((isRefl || isDiffuse) ? ((sumW > 1e-5f) ? saturate(sumA / sumW) : saturate(center.a)) : saturate(center.a));
    if (remodulateOut)
    {
        if (isRestir)
        {
            outRgb *= dxrRestirGuideRgb(px, rough, hasGuide, hasRestirSpecGuide);
        }
        else if (hasGuide)
        {
            const float3 guideRgb = max(tGuide.Load(int3(px, 0)).rgb, float3(0.0f, 0.0f, 0.0f));
            if (isDiffuse) { outRgb *= guideRgb; }
            else if (isRefl) { outRgb *= max(guideRgb, float3(0.04f, 0.04f, 0.04f)); }
        }
    }
    uOut0[px] = float4(outRgb, outA);
    if (!remodulateOut)
    {
        const float outVar = (sumW > 1e-5f) ? (sumVarW2 / (sumW * sumW)) : gaussVar;
        uOutMoments[px] = float2(outVar, 0.0f);
    }
}
)") + std::string(R"(
[numthreads(8, 8, 1)]
void CSDxrDenoiseAtrousStep2LdsMain(
    uint3 gid  : SV_GroupID,
    uint3 gtid : SV_GroupThreadID,
    uint  gidx : SV_GroupIndex)
{
    const uint packedTile = tTileList[uTileListOffset + gid.x];
    const int2 tileOrigin = int2(packedTile & 0xFFFFu, packedTile >> 16u) * 8;
    const int2 maxCoord = int2(max(int(uWidth) - 1, 0), max(int(uHeight) - 1, 0));
    const int2 ldsOrigin = tileOrigin - int2(4, 4);

    // Cooperative 16x16 LDS tile load (256 texels / 64 threads = exact 4 loads/thread vs 109 uncached loads/thread).
    // Guard halo reads by tTileClass != 0u so skipped TILE_ZERO tiles in ScratchA/ScratchB (e.g. previous
    // Diffuse GI step=4 residing in ScratchB before ReSTIR step=1) can never contaminate active neighbor tiles.
    [unroll]
    for (uint k = 0u; k < 4u; ++k)
    {
        const uint i = gidx + k * 64u;
        const int2 lp = clamp(ldsOrigin + int2(int(i & 15u), int(i >> 4u)), int2(0, 0), maxCoord);
        const uint ltc = tTileClass.Load(int3(lp >> 3, 0));
        const float lz = (ltc != 0u) ? tDepth0.Load(int3(lp, 0)) : 1e6f;
        sLds2LinZ[i] = lz;
        if (lz > 5e5f)
        {
            sLds2Src[i] = float4(0.0f, 0.0f, 0.0f, 0.0f);
            sLds2NormRough[i] = float4(0.0f, 0.0f, 1.0f, 1.0f);
            sLds2Var[i] = 0.0f;
        }
        else
        {
            sLds2Src[i] = dxrSanitizeColor(tSrc0.Load(int3(lp, 0)));
            const float3 lGb = tThinGBuf.Load(int3(lp, 0)).xyz;
            sLds2NormRough[i] = float4(dxrDenoiseDecodeNormal(lGb.xy), saturate(lGb.z));
            const float2 vm = tPrevMoments.Load(int3(lp, 0));
            const float v = max(vm.x, 0.0f);
            sLds2Var[i] = isfinite(v) ? v : 0.0f;
        }
    }
    GroupMemoryBarrierWithGroupSync();

    const int2 px = tileOrigin + int2(gtid.xy);
    if (px.x >= int(uWidth) || px.y >= int(uHeight))
    {
        return;
    }

    const bool rrBypassSpecular    = ((uPad0 & 1u) != 0u);
    const bool isDiffuse           = ((uPad0 & 4u) != 0u);
    const bool hasGuide            = ((uPad0 & 8u) != 0u);
    const bool remodulateOut       = ((uPad0 & 16u) != 0u);
    const bool isRestir            = ((uPad0 & 64u) != 0u);
    const bool hasRestirSpecGuide  = isRestir && ((uPad0 & 128u) != 0u);
    const bool specOnlyBuf         = ((uPad0 & 256u) != 0u);
    const float reflAlphaCut       = specOnlyBuf ? 0.005f : 0.05f;

    const int cx = int(gtid.x) + 4;
    const int cy = int(gtid.y) + 4;
    const uint cIdx = uint((cy << 4) + cx);
    const float linZ = sLds2LinZ[cIdx];
    const float4 center = sLds2Src[cIdx];
    const float4 centerNr = sLds2NormRough[cIdx];
    const float rough = centerNr.w;

    if (linZ > 5e5f)
    {
        uOut0[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
        return;
    }
    if (isDiffuse)
    {
        if (center.a <= 0.01f)
        {
            uOut0[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
            if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
            return;
        }
    }
    else if (isRestir)
    {
        if (center.a <= 0.5f)
        {
            uOut0[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
            if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
            return;
        }
    }
    else
    {
        const float bypassRigTag2 = (rough <= 0.08f && !rrBypassSpecular && hasGuide && saturate(tThinGBuf.Load(int3(px, 0)).a) < 0.20f)
            ? tGuide.Load(int3(px, 0)).a
            : 1.0f;
        const bool allowSharpBypass2 = rrBypassSpecular ||
            (rough <= 0.08f && !(bypassRigTag2 > 0.10f && bypassRigTag2 < 0.875f));
        if (center.a < 0.0f || (center.a >= reflAlphaCut && allowSharpBypass2))
        {
            uOut0[px] = center;
            if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
            return;
        }
        if ((specOnlyBuf && center.a < reflAlphaCut) ||
            (center.a < 0.01f && dot(max(center.rgb, 0.0f), float3(1.0f, 1.0f, 1.0f)) <= 1e-6f))
        {
            uOut0[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
            if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
            return;
        }
    }

    const bool isRefl = (!isDiffuse && !isRestir && center.a >= reflAlphaCut);
    const float histLen = clamp(tPrevFastHist.Load(int3(px, 0)).a, 1.0f, 32.0f);
    const float disoccRelax = 1.0f - saturate((histLen - 1.0f) * 0.50f);
    const float centerLuma = dxrLuma(center.rgb);

    float gaussVar = 0.0f;
    const float gk[3] = { 0.25f, 0.5f, 0.25f };
    [unroll]
    for (int vy = -1; vy <= 1; ++vy)
    {
        const int rowBase = ((cy + vy) << 4) + cx;
        const float gky = gk[vy + 1];
        [unroll]
        for (int vx = -1; vx <= 1; ++vx)
        {
            gaussVar += sLds2Var[uint(rowBase + vx)] * (gk[vx + 1] * gky);
        }
    }

    if (isRestir && centerLuma <= 1e-5f && gaussVar <= 1e-8f && histLen >= 4.0f)
    {
        uOut0[px] = float4(0.0f, 0.0f, 0.0f, 1.0f);
        if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
        return;
    }

    const float3 worldN = centerNr.xyz;
    const float2 uv = (float2(px) + 0.5f) * float2(uInvWidth, uInvHeight);
    float3 centerPos, centerRayDir, dPosDxPerZ, dPosDyPerZ;
    dxrDenoiseRayBasisFromLinZ(uv, linZ, centerPos, centerRayDir, dPosDxPerZ, dPosDyPerZ);
    const float3 viewDir = normalize(-centerPos + float3(0.0f, 0.0f, 1e-6f));
    const float ndotv = saturate(abs(dot(worldN, viewDir)));
    float3 planeN = worldN;
    if (isDiffuse)
    {
        const float zL = sLds2LinZ[uint((cy << 4) + (cx - 1))];
        const float zR = sLds2LinZ[uint((cy << 4) + (cx + 1))];
        const float zU = sLds2LinZ[uint(((cy - 1) << 4) + cx)];
        const float zD = sLds2LinZ[uint(((cy + 1) << 4) + cx)];
        planeN = dxrDiffuseGeomPlaneNormal(worldN, linZ, centerPos, centerRayDir, dPosDxPerZ, dPosDyPerZ, zL, zR, zU, zD);
    }
    const float ndotvPlane = saturate(abs(dot(planeN, viewDir)));
    const float nDotRay = dot(centerRayDir, planeN);
    const float nDotDx = dot(dPosDxPerZ, planeN);
    const float nDotDy = dot(dPosDyPerZ, planeN);
    const float nDotCenter = nDotRay * linZ;

    const float varBoost = lerp(2.4f, 1.0f, saturate((histLen - 1.0f) * 0.25f));
    const float baseSpecPhi = lerp(2.15f, 2.85f, saturate(rough * 2.2f));
    const float restirSharpSpec = isRestir ? (1.0f - smoothstep(0.03f, 0.08f, rough)) : 0.0f;
    const float phiLuma = isDiffuse
        ? 8.0f
        : (isRestir ? lerp(3.6f, 0.90f, restirSharpSpec) : lerp(baseSpecPhi, baseSpecPhi * 1.45f, disoccRelax));
    const float sigmaLumaFloor = isDiffuse
        ? max(centerLuma * 2.50f, 0.25f)
        : (isRestir ? max(centerLuma * lerp(0.24f, 0.06f, restirSharpSpec), lerp(0.016f, 0.006f, restirSharpSpec)) : max(centerLuma * 0.22f, 0.012f));
    const float sigmaLuma = phiLuma * sqrt(max(gaussVar * varBoost, 0.0f)) + sigmaLumaFloor;

    float specKernelAtten = 1.0f;
    float2 anisoAxis = float2(1.0f, 0.0f);
    float anisoStrength = 0.0f;
    if (isRefl)
    {
        bool hdOk = false;
        const float hitDist = dxrLoadLinearHitDist(px, hdOk);
        const float hitFactor = hdOk ? saturate(hitDist / max(linZ + hitDist, 0.15f)) : 0.55f;
        const float specNoiseNeed = saturate(sqrt(max(gaussVar, 0.0f)) / max(centerLuma * 0.35f + 0.015f, 0.015f));
        const float convTighten = lerp(1.0f, lerp(0.56f, 0.92f, specNoiseNeed), saturate((histLen - 6.0f) * (1.0f / 18.0f)));
        specKernelAtten = lerp(lerp(0.16f, 0.55f, specNoiseNeed), 1.0f, saturate((rough - 0.07f) * (0.55f + 1.45f * hitFactor))) * convTighten;
        specKernelAtten = lerp(specKernelAtten, max(specKernelAtten, 0.75f), disoccRelax);
        if (specKernelAtten <= 0.015f)
        {
            float3 fastRgb = max(center.rgb, 0.0f);
            if (remodulateOut && hasGuide)
            {
                const float3 guideRgb = max(tGuide.Load(int3(px, 0)).rgb, float3(0.0f, 0.0f, 0.0f));
                fastRgb *= max(guideRgb, float3(0.04f, 0.04f, 0.04f));
            }
            uOut0[px] = float4(fastRgb, saturate(center.a));
            if (!remodulateOut) { uOutMoments[px] = float2(gaussVar, 0.0f); }
            return;
        }
        const float2 nScreenProj = float2(nDotDx, nDotDy);
        const float nProjLenSq = dot(nScreenProj, nScreenProj);
        if (nProjLenSq > 1e-10f)
        {
            anisoAxis = nScreenProj * rsqrt(nProjLenSq);
            anisoStrength = (1.0f - ndotv) * (1.0f - smoothstep(0.15f, 0.60f, rough)) * 0.78f;
        }
    }

    const float distZCap = linZ * rcp(1.0f + linZ * 0.045f);
    const float diffGrazingPlaneScale = lerp(1.0f, 2.2f, saturate((1.0f - ndotvPlane) * 1.5f));
    const float diffPlaneSigma = clamp(distZCap * 0.014f * diffGrazingPlaneScale, 0.015f, 0.14f);
    const float planeDenom = isDiffuse
        ? diffPlaneSigma
        : min(max(distZCap * 0.028f, 0.015f), 0.75f);
    const float invNdvDiff = clamp(rcp(max(ndotvPlane, 0.10f)), 1.0f, 10.0f);
    const float maxDepthJump = isDiffuse
        ? max(distZCap * 0.22f * invNdvDiff, 0.25f * invNdvDiff)
        : max(distZCap * 0.055f, 0.06f);
    const float depthContDenom = max(distZCap * 0.035f, 0.04f);
    const float normPow = isRestir ? lerp(14.0f, 96.0f, restirSharpSpec) : lerp(28.0f, 12.0f, smoothstep(0.08f, 0.40f, rough));
    const float roughSigma = lerp(0.05f, 0.14f, saturate(rough * 2.5f));
    const float k5[5] = { 0.0625f, 0.25f, 0.375f, 0.25f, 0.0625f };
)") + std::string(R"(
    float3 sumRgb = float3(0.0f, 0.0f, 0.0f);
    float  sumA   = 0.0f;
    float  sumW   = 0.0f;
    float  sumVarW2 = 0.0f;

    if (isRestir)
    {
        // Full 5x5 LDS kernel at step=2 (0 extra VRAM loads; uses the 16x16 shared halo already loaded)
        // expands ReSTIR DI penumbra support to 13x13 across step 1+2, smoothing soft area shadows cleanly.
        [unroll]
        for (int dy = -2; dy <= 2; ++dy)
        {
            const float ky = k5[dy + 2];
            const int rowBase = ((cy + dy * 2) << 4) + cx;
            [unroll]
            for (int dx = -2; dx <= 2; ++dx)
            {
                const bool isCenterTap = (dx == 0 && dy == 0);
                const uint nbIdx = uint(rowBase + dx * 2);
                const float nbLinZ = sLds2LinZ[nbIdx];
                if (!isCenterTap && (nbLinZ > 5e5f || abs(nbLinZ - linZ) > maxDepthJump)) { continue; }
                float depthExpArg = 0.0f;
                if (!isCenterTap)
                {
                    const int2 nbPx = clamp(px + int2(dx, dy) * 2, int2(0, 0), maxCoord);
                    const int2 offPx = nbPx - px;
                    const float planeDist = abs((nDotRay + nDotDx * float(offPx.x) + nDotDy * float(offPx.y)) * nbLinZ - nDotCenter);
                    const float planeRatio = planeDist / planeDenom;
                    depthExpArg = isDiffuse
                        ? (planeRatio * planeRatio)
                        : (planeRatio + abs(nbLinZ - linZ) / depthContDenom);
                    if (depthExpArg > 12.5f) { continue; }
                }
                const float4 nb = sLds2Src[nbIdx];
                if (!isCenterTap && nb.a <= 0.5f) { continue; }

                float w = k5[dx + 2] * ky;
                if (!isCenterTap)
                {
                    const float nbLuma = dxrLuma(nb.rgb);
                    const float lumaDiff = abs(nbLuma - centerLuma);
                    const float lumaExpArg = lumaDiff / sigmaLuma;
                    if (lumaDiff > sigmaLuma * 6.5f || (lumaExpArg + depthExpArg) > 12.5f) { continue; }
                    const float4 nbNr = sLds2NormRough[nbIdx];
                    const float3 nbN = nbNr.xyz;
                    const float nbRough = nbNr.w;
                    const float wExp = exp(-(lumaExpArg + depthExpArg + abs(nbRough - rough) / 0.14f));
                    const float wNorm = isDiffuse
                        ? dxrDiffuseNormalWeight(saturate(dot(nbN, worldN)))
                        : pow(saturate(dot(nbN, worldN)), normPow);
                    w *= wExp * wNorm;
                }
                if (w > 1e-6f)
                {
                    sumRgb += max(nb.rgb, 0.0f) * w;
                    sumA += saturate(nb.a) * w;
                    sumW += w;
                    if (!remodulateOut) { sumVarW2 += sLds2Var[nbIdx] * (w * w); }
                }
            }
        }
    }
    else
    {
        [unroll]
        for (int dy = -2; dy <= 2; ++dy)
        {
            const float ky = k5[dy + 2];
            const int rowBase = ((cy + dy * 2) << 4) + cx;
            [unroll]
            for (int dx = -2; dx <= 2; ++dx)
            {
                const bool isCenterTap = (dx == 0 && dy == 0);
                const uint nbIdx = uint(rowBase + dx * 2);
                const float nbLinZ = sLds2LinZ[nbIdx];
                if (!isCenterTap && (nbLinZ > 5e5f || abs(nbLinZ - linZ) > maxDepthJump)) { continue; }
                float depthExpArg = 0.0f;
                if (!isCenterTap)
                {
                    const int2 nbPx = clamp(px + int2(dx, dy) * 2, int2(0, 0), maxCoord);
                    const int2 offPx = nbPx - px;
                    const float planeDist = abs((nDotRay + nDotDx * float(offPx.x) + nDotDy * float(offPx.y)) * nbLinZ - nDotCenter);
                    const float planeRatio = planeDist / planeDenom;
                    depthExpArg = isDiffuse
                        ? (planeRatio * planeRatio)
                        : (planeRatio + abs(nbLinZ - linZ) / depthContDenom);
                    if (depthExpArg > 12.5f) { continue; }
                }
                const float4 nb = sLds2Src[nbIdx];
                if (!isCenterTap)
                {
                    if (isDiffuse)
                    {
                        if (nb.a <= 0.01f) { continue; }
                    }
                    else
                    {
                        if (nb.a < 0.0f) { continue; }
                        const bool nbMatch = isRefl ? (nb.a >= reflAlphaCut) : (nb.a >= 0.0f && nb.a < reflAlphaCut);
                        if (!nbMatch) { continue; }
                    }
                }

                float w = k5[dx + 2] * ky;
                if (!isCenterTap)
                {
                    const float nbLuma = dxrLuma(nb.rgb);
                    const float lumaDiff = abs(nbLuma - centerLuma);
                    const float lumaExpArg = lumaDiff / sigmaLuma;
                    if (lumaDiff > sigmaLuma * 6.5f || (lumaExpArg + depthExpArg) > 12.5f) { continue; }
                    const float4 nbNr = sLds2NormRough[nbIdx];
                    const float3 nbN = nbNr.xyz;
                    const float nbRough = nbNr.w;
                    const float roughExpArg = isRefl ? (abs(nbRough - rough) / roughSigma) : 0.0f;
                    const float wExp = exp(-(lumaExpArg + depthExpArg + roughExpArg));
                    const float wNorm = isDiffuse
                        ? dxrDiffuseNormalWeight(saturate(dot(nbN, worldN)))
                        : pow(saturate(dot(nbN, worldN)), normPow);
                    float wAniso = 1.0f;
                    if (isRefl && anisoStrength > 0.01f)
                    {
                        const float2 dir2 = normalize(float2(float(dx), float(dy)));
                        const float alignN = abs(dot(dir2, anisoAxis));
                        const float perpSq = saturate(1.0f - alignN * alignN);
                        wAniso = lerp(1.0f, 1.0f - anisoStrength, perpSq);
                    }
                    w *= (isRefl ? specKernelAtten : 1.0f) * wAniso * wExp * wNorm;
                }
                if (w > 1e-6f)
                {
                    sumRgb += max(nb.rgb, 0.0f) * w;
                    sumA += saturate(nb.a) * w;
                    sumW += w;
                    if (!remodulateOut) { sumVarW2 += sLds2Var[nbIdx] * (w * w); }
                }
            }
        }
    }

    float3 outRgb = (sumW > 1e-5f) ? (sumRgb / sumW) : max(center.rgb, 0.0f);
    const float outA = isRestir
        ? 1.0f
        : ((isRefl || isDiffuse) ? ((sumW > 1e-5f) ? saturate(sumA / sumW) : saturate(center.a)) : saturate(center.a));
    if (remodulateOut)
    {
        if (isRestir)
        {
            outRgb *= dxrRestirGuideRgb(px, rough, hasGuide, hasRestirSpecGuide);
        }
        else if (hasGuide)
        {
            const float3 guideRgb = max(tGuide.Load(int3(px, 0)).rgb, float3(0.0f, 0.0f, 0.0f));
            if (isDiffuse) { outRgb *= guideRgb; }
            else if (isRefl) { outRgb *= max(guideRgb, float3(0.04f, 0.04f, 0.04f)); }
        }
    }
    uOut0[px] = float4(outRgb, outA);
    if (!remodulateOut)
    {
        const float outVar = (sumW > 1e-5f) ? (sumVarW2 / (sumW * sumW)) : gaussVar;
        uOutMoments[px] = float2(outVar, 0.0f);
    }
}
)");
    return kDxrDenoiseHlsl.c_str();
}

const char* firedodoGetGpuBcnMipAndCompressComputeHlsl() noexcept
{
    // Strict per-entry resource isolation (guarantees 0 D3D12 Debug Layer SRV/UAV state conflicts):
    //   - CSUnpackBaseMip0Main       : reads tRawIn (t0), writes uMipScratch (u0)
    //   - CSDownsampleMipPyramidMain : reads & writes uMipScratch (u0) at disjoint gSrcByteOffset / gDstByteOffset
    //   - CSEncodeBc1Main            : reads tMipIn (t1), writes uOutBlocks (u1, 8B uint2)
    //   - CSEncodeBc3Main            : reads tMipIn (t1), writes uOutBlocks (u1, 16B uint4)
    //   - CSEncodeBc5Main            : reads tMipIn (t1), writes uOutBlocks (u1, 16B uint4)
    static const std::string kGpuBcnMipAndCompressComputeHlsl = std::string(R"(
cbuffer GpuBcnDispatchCB : register(b0)
{
    uint  gSrcWidth;
    uint  gSrcHeight;
    uint  gDstWidth;
    uint  gDstHeight;
    uint  gSrcByteOffset;
    uint  gDstByteOffset;
    uint  gDstRowPitch;
    uint  gModeFlags;
    uint  gSrcComponents;
    uint  gBlockBytes;
    float gAlphaCutoff;
    uint  gMipLevel;
    uint  gPad2;
    uint  gPad3;
    uint  gPad4;
    uint  gPad5;
};

ByteAddressBuffer   tRawIn      : register(t0);
ByteAddressBuffer   tMipIn      : register(t1);
RWByteAddressBuffer uMipScratch : register(u0);
RWByteAddressBuffer uOutBlocks  : register(u1);

uint packRgba8Uint(uint4 c)
{
    const uint4 cl = min(c, uint4(255u, 255u, 255u, 255u));
    return cl.x | (cl.y << 8u) | (cl.z << 16u) | (cl.w << 24u);
}

uint4 unpackRgba8Uint(uint p)
{
    return uint4(
        p & 0xFFu,
        (p >> 8u) & 0xFFu,
        (p >> 16u) & 0xFFu,
        (p >> 24u) & 0xFFu);
}

float bcnSrgbToLinearCh(float c)
{
    return (c <= 0.04045f)
        ? (c * (1.0f / 12.92f))
        : pow(max((c + 0.055f) * (1.0f / 1.055f), 0.0f), 2.4f);
}

float3 bcnSrgbToLinear(float3 s)
{
    return float3(
        bcnSrgbToLinearCh(s.r),
        bcnSrgbToLinearCh(s.g),
        bcnSrgbToLinearCh(s.b));
}

float bcnLinearToSrgbCh(float c)
{
    c = saturate(c);
    const float outS = (c <= 0.0031308f)
        ? (c * 12.92f)
        : (1.055f * pow(c, 1.0f / 2.4f) - 0.055f);
    return saturate(outS);
}

float3 bcnLinearToSrgb(float3 l)
{
    return float3(
        bcnLinearToSrgbCh(l.r),
        bcnLinearToSrgbCh(l.g),
        bcnLinearToSrgbCh(l.b));
}

uint loadRawByteUnaligned(uint byteAddr)
{
    const uint word = tRawIn.Load(byteAddr & ~3u);
    return (word >> ((byteAddr & 3u) * 8u)) & 0xFFu;
}

uint4 loadRawTexelRgba8(uint sx, uint sy, uint srcW, uint srcH, uint comp, uint srcRowPitch)
{
    sx = min(sx, srcW - 1u);
    sy = min(sy, srcH - 1u);
    if ((gModeFlags & 0x01u) != 0u)
    {
        sy = (srcH - 1u) - sy;
    }

    const uint byteAddr = gSrcByteOffset + sy * srcRowPitch + sx * comp;
    if (comp == 4u && (byteAddr & 3u) == 0u)
    {
        return unpackRgba8Uint(tRawIn.Load(byteAddr));
    }
    if (comp == 1u)
    {
        const uint c0 = loadRawByteUnaligned(byteAddr);
        return ((gModeFlags & 0x10u) != 0u)
            ? uint4(255u, 255u, 255u, c0)
            : uint4(c0, c0, c0, 255u);
    }
    if (comp == 2u)
    {
        const uint c0 = loadRawByteUnaligned(byteAddr + 0u);
        const uint c1 = loadRawByteUnaligned(byteAddr + 1u);
        return ((gModeFlags & 0x02u) != 0u)
            ? uint4(c0, c1, 255u, 255u)
            : uint4(c0, c0, c0, c1);
    }
    if (comp == 3u)
    {
        const uint c0 = loadRawByteUnaligned(byteAddr + 0u);
        const uint c1 = loadRawByteUnaligned(byteAddr + 1u);
        const uint c2 = loadRawByteUnaligned(byteAddr + 2u);
        return uint4(c0, c1, c2, 255u);
    }
    const uint r = loadRawByteUnaligned(byteAddr + 0u);
    const uint g = loadRawByteUnaligned(byteAddr + 1u);
    const uint b = loadRawByteUnaligned(byteAddr + 2u);
    const uint a = loadRawByteUnaligned(byteAddr + 3u);
    return uint4(r, g, b, a);
}

[numthreads(8, 8, 1)]
void CSUnpackBaseMip0Main(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= gDstWidth || dtid.y >= gDstHeight || gSrcWidth == 0u || gSrcHeight == 0u)
    {
        return;
    }

    const uint comp = clamp(gSrcComponents, 1u, 4u);
    const uint srcRowPitch = (gPad2 != 0u) ? gPad2 : (gSrcWidth * comp);
    const uint dstRowPitch = (gDstRowPitch != 0u) ? gDstRowPitch : (gDstWidth * 4u);
    const bool isNormalMap = ((gModeFlags & 0x02u) != 0u);
    const bool preserveZeroAlphaRgb = ((gModeFlags & 0x40u) != 0u);
    const bool alphaWeighted = ((gModeFlags & (0x04u | 0x08u)) != 0u) && !isNormalMap;
    const bool cutoutAlphaBleed = !preserveZeroAlphaRgb && !isNormalMap && ((gModeFlags & (0x04u | 0x08u)) != 0u) && (comp == 4u);

    uint4 outRgba = uint4(255u, 255u, 255u, 255u);
    if (gSrcWidth == gDstWidth && gSrcHeight == gDstHeight)
    {
        outRgba = loadRawTexelRgba8(dtid.x, dtid.y, gSrcWidth, gSrcHeight, comp, srcRowPitch);
        // Paket 4 + Reborn BoM addon fix: Bleed solid neighbor RGB ONLY into blank black/white matte
        // transparent texels (a < 16 with near-black or near-white RGB) so hair strands stay halo-free
        // while real painted RGB under a == 0 (BoM skin reused by DIFFUSE_ALPHA_MODE_NONE body addons)
        // is NEVER erased to pitch black!
        const bool isBlankMatteTexel =
            (max(max(outRgba.r, outRgba.g), outRgba.b) <= 16u) ||
            (min(min(outRgba.r, outRgba.g), outRgba.b) >= 240u);
        if (cutoutAlphaBleed && outRgba.a < 16u && isBlankMatteTexel)
        {
            float3 solidBleedRgb = float3(0.0f, 0.0f, 0.0f);
            float solidBleedW = 0.0f;
            float3 softBleedRgb = float3(0.0f, 0.0f, 0.0f);
            float softBleedW = 0.0f;
            [unroll]
            for (int oy = -1; oy <= 1; ++oy)
            {
                const uint sy = uint(clamp(int(dtid.y) + oy, 0, int(gSrcHeight) - 1));
                [unroll]
                for (int ox = -1; ox <= 1; ++ox)
                {
                    if (ox == 0 && oy == 0) { continue; }
                    const uint sx = uint(clamp(int(dtid.x) + ox, 0, int(gSrcWidth) - 1));
                    const uint4 nb = loadRawTexelRgba8(sx, sy, gSrcWidth, gSrcHeight, comp, srcRowPitch);
                    const float dirW = (ox == 0 || oy == 0) ? 1.5f : 1.0f;
                    if (nb.a >= 16u)
                    {
                        const float nbW = float(nb.a) * dirW;
                        solidBleedRgb += float3(nb.rgb) * nbW;
                        solidBleedW += nbW;
                    }
                    else if (nb.a > outRgba.a)
                    {
                        const float nbW = float(nb.a) * dirW;
                        softBleedRgb += float3(nb.rgb) * nbW;
                        softBleedW += nbW;
                    }
                }
            }
            if (solidBleedW > 0.0f)
            {
                outRgba.rgb = uint3(clamp(solidBleedRgb / solidBleedW + 0.5f, 0.0f, 255.0f));
            }
            else if (softBleedW > 0.0f)
            {
                outRgba.rgb = uint3(clamp(softBleedRgb / softBleedW + 0.5f, 0.0f, 255.0f));
            }
        }
    }
    else if (gSrcWidth >= gDstWidth && gSrcHeight >= gDstHeight &&
             (gSrcWidth % gDstWidth) == 0u && (gSrcHeight % gDstHeight) == 0u &&
             (gSrcWidth / gDstWidth) <= 4u && (gSrcHeight / gDstHeight) <= 4u)
    {
        const uint scaleX = gSrcWidth / gDstWidth;
        const uint scaleY = gSrcHeight / gDstHeight;
        const uint baseX = dtid.x * scaleX;
        const uint baseY = dtid.y * scaleY;
        float3 sumRgb = float3(0.0f, 0.0f, 0.0f);
        float3 sumPlainRgb = float3(0.0f, 0.0f, 0.0f);
        float sumW = 0.0f;
        float sumA = 0.0f;
        float maxA = 0.0f;
        const float tapCount = float(scaleX * scaleY);

        [unroll]
        for (uint ky = 0u; ky < 4u; ++ky)
        {
            if (ky < scaleY)
            {
                [unroll]
                for (uint kx = 0u; kx < 4u; ++kx)
                {
                    if (kx < scaleX)
                    {
                        const uint4 tU = loadRawTexelRgba8(baseX + kx, baseY + ky, gSrcWidth, gSrcHeight, comp, srcRowPitch);
                        const float4 t = float4(tU);
                        const float a01 = t.a * (1.0f / 255.0f);
                        sumPlainRgb += t.rgb;
                        sumRgb += t.rgb * a01;
                        sumW += a01;
                        sumA += t.a;
                        maxA = max(maxA, t.a);
                    }
                }
            }
        }

        const bool effAlphaWeighted = alphaWeighted && !preserveZeroAlphaRgb;
        const float3 plainRgb = sumPlainRgb / max(tapCount, 1.0f);
        float3 avgRgb = (effAlphaWeighted && sumW > 1e-4f)
            ? (sumRgb / sumW)
            : plainRgb;
        const bool plainIsBlankMatte =
            (max(max(plainRgb.r, plainRgb.g), plainRgb.b) <= 16.0f) ||
            (min(min(plainRgb.r, plainRgb.g), plainRgb.b) >= 240.0f);
        if (effAlphaWeighted && sumW <= 1e-4f && plainIsBlankMatte)
        {
            float3 bleedRgb = float3(0.0f, 0.0f, 0.0f);
            float bleedW = 0.0f;
            const int sxMin = max(int(baseX) - 1, 0);
            const int sxMax = min(int(baseX + scaleX), int(gSrcWidth) - 1);
            const int syMin = max(int(baseY) - 1, 0);
            const int syMax = min(int(baseY + scaleY), int(gSrcHeight) - 1);
            [loop]
            for (int sy = syMin; sy <= syMax; ++sy)
            {
                [loop]
                for (int sx = sxMin; sx <= sxMax; ++sx)
                {
                    const uint4 nb = loadRawTexelRgba8(uint(sx), uint(sy), gSrcWidth, gSrcHeight, comp, srcRowPitch);
                    if (nb.a > 0u)
                    {
                        const float nbW = float(nb.a);
                        bleedRgb += float3(nb.rgb) * nbW;
                        bleedW += nbW;
                    }
                }
            }
            if (bleedW > 0.0f)
            {
                avgRgb = bleedRgb / bleedW;
            }
        }
        float avgA = sumA / max(tapCount, 1.0f);
        if ((gModeFlags & 0x08u) != 0u)
        {
            avgA = lerp(avgA, maxA, 0.55f);
        }
        outRgba = uint4(clamp(float4(avgRgb, avgA) + 0.5f, 0.0f, 255.0f));
    }
    else
    {
        const float u = (float(dtid.x) + 0.5f) * (float(gSrcWidth) / float(gDstWidth)) - 0.5f;
        const float v = (float(dtid.y) + 0.5f) * (float(gSrcHeight) / float(gDstHeight)) - 0.5f;
        const int x0 = clamp(int(floor(u)), 0, int(gSrcWidth) - 1);
        const int y0 = clamp(int(floor(v)), 0, int(gSrcHeight) - 1);
        const int x1 = min(x0 + 1, int(gSrcWidth) - 1);
        const int y1 = min(y0 + 1, int(gSrcHeight) - 1);
        const float fx = saturate(u - floor(u));
        const float fy = saturate(v - floor(v));

        const float4 p00 = float4(loadRawTexelRgba8(uint(x0), uint(y0), gSrcWidth, gSrcHeight, comp, srcRowPitch));
        const float4 p10 = float4(loadRawTexelRgba8(uint(x1), uint(y0), gSrcWidth, gSrcHeight, comp, srcRowPitch));
        const float4 p01 = float4(loadRawTexelRgba8(uint(x0), uint(y1), gSrcWidth, gSrcHeight, comp, srcRowPitch));
        const float4 p11 = float4(loadRawTexelRgba8(uint(x1), uint(y1), gSrcWidth, gSrcHeight, comp, srcRowPitch));

        const float4 interp = lerp(lerp(p00, p10, fx), lerp(p01, p11, fx), fy);
        float3 interpRgb = interp.rgb;
        if (cutoutAlphaBleed)
        {
            const float w00 = (1.0f - fx) * (1.0f - fy) * (p00.a * (1.0f / 255.0f));
            const float w10 = fx * (1.0f - fy) * (p10.a * (1.0f / 255.0f));
            const float w01 = (1.0f - fx) * fy * (p01.a * (1.0f / 255.0f));
            const float w11 = fx * fy * (p11.a * (1.0f / 255.0f));
            const float sumAW = w00 + w10 + w01 + w11;
            if (sumAW > 1e-4f)
            {
                interpRgb = (p00.rgb * w00 + p10.rgb * w10 + p01.rgb * w01 + p11.rgb * w11) / sumAW;
            }
        }
        outRgba = uint4(clamp(float4(interpRgb, interp.a) + 0.5f, 0.0f, 255.0f));
    }

    const uint dstByteAddr = gDstByteOffset + dtid.y * dstRowPitch + dtid.x * 4u;
    uMipScratch.Store(dstByteAddr, packRgba8Uint(outRgba));
}
)") + std::string(R"(
uint4 loadScratchTexelClamped(int sx, int sy, uint srcW, uint srcH, uint srcRowPitch)
{
    const uint cx = uint(clamp(sx, 0, int(srcW) - 1));
    const uint cy = uint(clamp(sy, 0, int(srcH) - 1));
    const uint addr = gSrcByteOffset + cy * srcRowPitch + cx * 4u;
    return unpackRgba8Uint(uMipScratch.Load(addr));
}

[numthreads(8, 8, 1)]
void CSDownsampleMipPyramidMain(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= gDstWidth || dtid.y >= gDstHeight || gSrcWidth == 0u || gSrcHeight == 0u)
    {
        return;
    }

    const uint srcRowPitch = (gPad2 != 0u) ? gPad2 : (gSrcWidth * 4u);
    const uint dstRowPitch = (gDstRowPitch != 0u) ? gDstRowPitch : (gDstWidth * 4u);

    const bool isNormalMap          = (gModeFlags & 0x02u) != 0u;
    const bool alphaWeighted        = (gModeFlags & (0x04u | 0x08u)) != 0u;
    const bool preserveCov          = (gModeFlags & 0x08u) != 0u;
    const bool wantKaiser           = (gModeFlags & 0x20u) != 0u;
    const bool preserveZeroAlphaRgb = (gModeFlags & 0x40u) != 0u;
    const bool srgbGamma            = (gModeFlags & 0x100u) != 0u;

    const bool oddX = ((gSrcWidth & 1u) != 0u) && (gSrcWidth > 1u);
    const bool oddY = ((gSrcHeight & 1u) != 0u) && (gSrcHeight > 1u);
    const bool useKaiser4 = wantKaiser && !preserveCov && !isNormalMap && !oddX && !oddY && (gSrcWidth >= 4u) && (gSrcHeight >= 4u);

    int baseX = int(dtid.x * 2u);
    int baseY = int(dtid.y * 2u);
    uint tapsX = (gSrcWidth == 1u) ? 1u : (oddX ? 3u : 2u);
    uint tapsY = (gSrcHeight == 1u) ? 1u : (oddY ? 3u : 2u);
    float wx[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
    float wy[4] = { 1.0f, 0.0f, 0.0f, 0.0f };

    if (useKaiser4)
    {
        baseX -= 1;
        baseY -= 1;
        tapsX = 4u;
        tapsY = 4u;
        wx[0] = -0.045f; wx[1] = 0.545f; wx[2] = 0.545f; wx[3] = -0.045f;
        wy[0] = -0.045f; wy[1] = 0.545f; wy[2] = 0.545f; wy[3] = -0.045f;
    }
    else
    {
        if (tapsX == 1u) { wx[0] = 1.0f; }
        else if (tapsX == 2u) { wx[0] = 0.5f; wx[1] = 0.5f; }
        else
        {
            const float invSrcW = 1.0f / float(max(gSrcWidth, 1u));
            const float f0 = float(max(gSrcWidth - dtid.x * 2u, 1u)) * invSrcW * 0.5f;
            const float f2 = float(dtid.x * 2u + 1u) * invSrcW * 0.5f;
            const float f1 = max(1.0f - f0 - f2, 0.25f);
            const float normX = 1.0f / (f0 + f1 + f2);
            wx[0] = f0 * normX; wx[1] = f1 * normX; wx[2] = f2 * normX;
        }

        if (tapsY == 1u) { wy[0] = 1.0f; }
        else if (tapsY == 2u) { wy[0] = 0.5f; wy[1] = 0.5f; }
        else
        {
            const float invSrcH = 1.0f / float(max(gSrcHeight, 1u));
            const float g0 = float(max(gSrcHeight - dtid.y * 2u, 1u)) * invSrcH * 0.5f;
            const float g2 = float(dtid.y * 2u + 1u) * invSrcH * 0.5f;
            const float g1 = max(1.0f - g0 - g2, 0.25f);
            const float normY = 1.0f / (g0 + g1 + g2);
            wy[0] = g0 * normY; wy[1] = g1 * normY; wy[2] = g2 * normY;
        }
    }

    uint4 outRgba = uint4(0u, 0u, 0u, 255u);
    if (isNormalMap)
    {
        float3 sumN = float3(0.0f, 0.0f, 0.0f);
        float sumB = 0.0f;
        float sumA = 0.0f;
        [unroll]
        for (uint ky = 0u; ky < 4u; ++ky)
        {
            if (ky < tapsY)
            {
                [unroll]
                for (uint kx = 0u; kx < 4u; ++kx)
                {
                    if (kx < tapsX)
                    {
                        const float w = wx[kx] * wy[ky];
                        const float4 t = float4(loadScratchTexelClamped(baseX + int(kx), baseY + int(ky), gSrcWidth, gSrcHeight, srcRowPitch));
                        const float2 xy = t.rg * (2.0f / 255.0f) - 1.0f;
                        const float z = sqrt(saturate(1.0f - dot(xy, xy)));
                        sumN += float3(xy, z) * w;
                        sumB += t.b * w;
                        sumA += t.a * w;
                    }
                }
            }
        }
        const float nLenSq = dot(sumN, sumN);
        const float3 unitN = (nLenSq > 1e-8f) ? (sumN * rsqrt(nLenSq)) : float3(0.0f, 0.0f, 1.0f);
        const float2 encRg = saturate(unitN.xy * 0.5f + 0.5f) * 255.0f;
        outRgba = uint4(clamp(float4(encRg.x, encRg.y, sumB, sumA) + 0.5f, 0.0f, 255.0f));
    }
    else
    {
        const float effCutoff = (gAlphaCutoff > 0.01f && gAlphaCutoff < 0.99f) ? gAlphaCutoff : 0.5f;
        float3 sumPlainRgb = float3(0.0f, 0.0f, 0.0f);
        float3 sumAlphaRgb = float3(0.0f, 0.0f, 0.0f);
        float sumW = 0.0f;
        float sumAlphaW = 0.0f;
        float sumA = 0.0f;
        float minA = 1.0f;
        float maxA = 0.0f;
        float aboveCutoffW = 0.0f;
        uint subCutoffNonZeroTaps = 0u;

        [unroll]
        for (uint ky = 0u; ky < 4u; ++ky)
        {
            if (ky < tapsY)
            {
                [unroll]
                for (uint kx = 0u; kx < 4u; ++kx)
                {
                    if (kx < tapsX)
                    {
                        const float w = wx[kx] * wy[ky];
                        const uint4 tU = loadScratchTexelClamped(baseX + int(kx), baseY + int(ky), gSrcWidth, gSrcHeight, srcRowPitch);
                        const float4 t255 = float4(tU);
                        float3 rgb01 = t255.rgb * (1.0f / 255.0f);
                        if (srgbGamma)
                        {
                            rgb01 = bcnSrgbToLinear(rgb01);
                        }
                        const float a01 = t255.a * (1.0f / 255.0f);
                        sumPlainRgb += rgb01 * w;
                        sumAlphaRgb += rgb01 * (w * a01);
                        sumW += w;
                        sumAlphaW += w * a01;
                        sumA += a01 * w;
                        minA = min(minA, a01);
                        maxA = max(maxA, a01);
                        if (a01 >= effCutoff)
                        {
                            aboveCutoffW += w;
                        }
                        else if (a01 > 0.02f)
                        {
                            ++subCutoffNonZeroTaps;
                        }
                    }
                }
            }
        }

        const float invW = 1.0f / max(sumW, 1e-6f);
        // Alpha-weight RGB unless 0x40u explicitly preserves zero-alpha non-black RGB (emissive/none modes).
        const bool effAlphaWeighted = (alphaWeighted || preserveCov) && !preserveZeroAlphaRgb;
        float3 outRgb01 = sumPlainRgb * invW;
        if (effAlphaWeighted && sumAlphaW > 1e-5f)
        {
            outRgb01 = (sumAlphaW < (sumW * 0.996f)) ? (sumAlphaRgb / sumAlphaW) : (sumPlainRgb * invW);
        }
        outRgb01 = saturate(outRgb01);
        if (srgbGamma)
        {
            outRgb01 = bcnLinearToSrgb(outRgb01);
        }
        float outA01 = saturate(sumA * invW);
        const bool autoCutout = !preserveZeroAlphaRgb && (minA < 0.02f) && (maxA > 0.54f) &&
                                (aboveCutoffW > 0.0f) && (subCutoffNonZeroTaps == 0u);
        if (preserveCov)
        {
            // Match downsampleRgba8Mip2x2's alpha policy exactly. Read four
            // clamped U8 taps independently of the odd-size RGB filter. Edge
            // duplicates count separately, including a 2x1 or 1x2 source.
            const int maskX = int(dtid.x * 2u);
            const int maskY = int(dtid.y * 2u);
            const uint a00 = loadScratchTexelClamped(maskX, maskY, gSrcWidth, gSrcHeight, srcRowPitch).a;
            const uint a10 = loadScratchTexelClamped(maskX + 1, maskY, gSrcWidth, gSrcHeight, srcRowPitch).a;
            const uint a01 = loadScratchTexelClamped(maskX, maskY + 1, gSrcWidth, gSrcHeight, srcRowPitch).a;
            const uint a11 = loadScratchTexelClamped(maskX + 1, maskY + 1, gSrcWidth, gSrcHeight, srcRowPitch).a;
            const uint sumMaskA = a00 + a10 + a01 + a11;
            const uint averageMaskA = (sumMaskA + 2u) >> 2u;
            uint maskA = averageMaskA;
            if (sumMaskA > 0u && sumMaskA < 1016u)
            {
                const uint maxMaskA = max(max(a00, a10), max(a01, a11));
                const uint passCount = (a00 >= 128u ? 1u : 0u) + (a10 >= 128u ? 1u : 0u) +
                                       (a01 >= 128u ? 1u : 0u) + (a11 >= 128u ? 1u : 0u);
                maskA = min(255u, max(averageMaskA, (averageMaskA * 5u + maxMaskA * 3u + 4u) >> 3u));
                if (passCount >= 2u && maskA < 132u)
                {
                    maskA = 132u;
                }
            }
            outA01 = float(maskA) * (1.0f / 255.0f);
        }
        else if (autoCutout && outA01 > 0.0f && outA01 < 0.996f)
        {
            const float blendedA = saturate(lerp(outA01, maxA, 0.58f));
            if (aboveCutoffW > 0.0f && (gMipLevel == 0u || gMipLevel <= 5u))
            {
                const float covFloor = min(maxA, max(effCutoff + 0.08f, blendedA));
                outA01 = saturate(max(blendedA, covFloor));
            }
            else
            {
                outA01 = blendedA;
            }
        }
        outRgba = uint4(clamp(float4(outRgb01, outA01) * 255.0f + 0.5f, 0.0f, 255.0f));
    }

    const uint dstByteAddr = gDstByteOffset + dtid.y * dstRowPitch + dtid.x * 4u;
    uMipScratch.Store(dstByteAddr, packRgba8Uint(outRgba));
}
)") + std::string(R"(
void loadMipBlock4x4(uint bx, uint by, uint mipW, uint mipH, uint srcRowPitch, out uint4 outTexels[16])
{
    const uint baseX = bx * 4u;
    const uint baseY = by * 4u;
    [unroll]
    for (uint ly = 0u; ly < 4u; ++ly)
    {
        const uint py = min(baseY + ly, mipH - 1u);
        const uint rowAddr = gSrcByteOffset + py * srcRowPitch;
        [unroll]
        for (uint lx = 0u; lx < 4u; ++lx)
        {
            const uint px = min(baseX + lx, mipW - 1u);
            outTexels[ly * 4u + lx] = unpackRgba8Uint(tMipIn.Load(rowAddr + px * 4u));
        }
    }
}

uint packRgb565Int(int r, int g, int b)
{
    const uint r5 = uint(clamp((r * 31 + 127) / 255, 0, 31));
    const uint g6 = uint(clamp((g * 63 + 127) / 255, 0, 63));
    const uint b5 = uint(clamp((b * 31 + 127) / 255, 0, 31));
    return (r5 << 11u) | (g6 << 5u) | b5;
}

int3 unpackRgb565To888(uint c565)
{
    const int r5 = int((c565 >> 11u) & 31u);
    const int g6 = int((c565 >> 5u) & 63u);
    const int b5 = int(c565 & 31u);
    return int3((r5 << 3) | (r5 >> 2), (g6 << 2) | (g6 >> 4), (b5 << 3) | (b5 >> 2));
}

uint2 encodeBc1ColorBlockWords(uint4 texels[16], bool weightByAlpha)
{
    const bool hasZeroAlphaNonBlack = ((gModeFlags & 0x40u) != 0u);
    bool hasAnyNonBlack = false;
    [unroll]
    for (uint s = 0u; s < 16u; ++s)
    {
        const bool nonBlack = ((texels[s].r | texels[s].g | texels[s].b) != 0u);
        hasAnyNonBlack = hasAnyNonBlack || nonBlack;
    }

    int3 minC = int3(255, 255, 255);
    int3 maxC = int3(0, 0, 0);
    float3 wSumC = float3(0.0f, 0.0f, 0.0f);
    float wTotal = 0.0f;
    int3 plainSumC = int3(0, 0, 0);

    [unroll]
    for (uint i = 0u; i < 16u; ++i)
    {
        const int3 rgb = int3(texels[i].rgb);
        const uint a = texels[i].a;
        const bool nonBlackOrOpaque = ((texels[i].r | texels[i].g | texels[i].b | a) != 0u);
        plainSumC += rgb;
        if (!weightByAlpha)
        {
            minC = min(minC, rgb);
            maxC = max(maxC, rgb);
            wSumC += float3(rgb);
            wTotal += 1.0f;
        }
        else if (hasZeroAlphaNonBlack)
        {
            // Preserve non-zero RGB on a==0 texels (DIFFUSE_ALPHA_MODE_EMISSIVE pumpkin shell, DIFFUSE_ALPHA_MODE_NONE, gloss/env):
            // weight every non-(0,0,0,0) texel equally with 1.0f; ONLY ignore pure transparent black (0,0,0,0)!
            if (nonBlackOrOpaque)
            {
                minC = min(minC, rgb);
                maxC = max(maxC, rgb);
                wSumC += float3(rgb);
                wTotal += 1.0f;
            }
        }
        else if (a > 0u)
        {
            minC = min(minC, rgb);
            maxC = max(maxC, rgb);
            const float w = max(float(a) * (1.0f / 255.0f), 0.05f);
            wSumC += float3(rgb) * w;
            wTotal += w;
        }
    }

    if (wTotal <= 0.0f && !hasAnyNonBlack)
    {
        return uint2(0u, 0u);
    }
    if (wTotal <= 0.0f)
    {
        minC = int3(255, 255, 255);
        maxC = int3(0, 0, 0);
        [unroll]
        for (uint f = 0u; f < 16u; ++f)
        {
            const int3 rgbF = int3(texels[f].rgb);
            minC = min(minC, rgbF);
            maxC = max(maxC, rgbF);
        }
        wSumC = float3(plainSumC);
        wTotal = 16.0f;
    }

    const int3 range = maxC - minC;
    const int3 inset = range >> 4;
    int3 e0 = minC + inset;
    int3 e1 = maxC - inset;

    // Mean-centered covariance + 2-step power iteration seeded from dominant bbox channel.
    const float3 meanC = wSumC / wTotal;
    float3 axis = (range.x > range.y && range.x >= range.z)
        ? float3(1.0f, 0.25f, 0.25f)
        : ((range.z > range.y && range.z > range.x) ? float3(0.25f, 0.25f, 1.0f) : float3(0.25f, 1.0f, 0.25f));

    [unroll]
    for (uint iter = 0u; iter < 2u; ++iter)
    {
        float3 nextAxis = float3(0.0f, 0.0f, 0.0f);
        [unroll]
        for (uint k = 0u; k < 16u; ++k)
        {
            float w = 1.0f;
            if (weightByAlpha)
            {
                if (hasZeroAlphaNonBlack)
                {
                    w = ((texels[k].r | texels[k].g | texels[k].b | texels[k].a) != 0u) ? 1.0f : 0.0f;
                }
                else
                {
                    w = float(texels[k].a) * (1.0f / 255.0f);
                }
            }
            const float3 d = (float3(texels[k].rgb) - meanC) * w;
            nextAxis += d * dot(d, axis);
        }
        const float lenSq = dot(nextAxis, nextAxis);
        if (lenSq > 1e-6f)
        {
            axis = nextAxis * rsqrt(lenSq);
        }
    }

    if (axis.x < 0.0f) { const int t = e0.x; e0.x = e1.x; e1.x = t; }
    if (axis.y < 0.0f) { const int t = e0.y; e0.y = e1.y; e1.y = t; }
    if (axis.z < 0.0f) { const int t = e0.z; e0.z = e1.z; e1.z = t; }

    uint c0 = packRgb565Int(e0.x, e0.y, e0.z);
    uint c1 = packRgb565Int(e1.x, e1.y, e1.z);

    // 5:6:5 straddle refinement for low-variance / flat blocks.
    if (c0 == c1)
    {
        const int3 avg = int3(clamp(meanC + 0.5f, 0.0f, 255.0f));
        int loR5 = (avg.x * 31) / 255;
        if (((loR5 << 3) | (loR5 >> 2)) > avg.x && loR5 > 0) --loR5;
        const int hiR5 = (((loR5 << 3) | (loR5 >> 2)) < avg.x && loR5 < 31) ? (loR5 + 1) : loR5;

        int loG6 = (avg.y * 63) / 255;
        if (((loG6 << 2) | (loG6 >> 4)) > avg.y && loG6 > 0) --loG6;
        const int hiG6 = (((loG6 << 2) | (loG6 >> 4)) < avg.y && loG6 < 63) ? (loG6 + 1) : loG6;

        int loB5 = (avg.z * 31) / 255;
        if (((loB5 << 3) | (loB5 >> 2)) > avg.z && loB5 > 0) --loB5;
        const int hiB5 = (((loB5 << 3) | (loB5 >> 2)) < avg.z && loB5 < 31) ? (loB5 + 1) : loB5;

        c0 = uint((hiR5 << 11) | (hiG6 << 5) | hiB5);
        c1 = uint((loR5 << 11) | (loG6 << 5) | loB5);
    }

    if (c0 < c1)
    {
        const uint tmp = c0;
        c0 = c1;
        c1 = tmp;
    }
    const uint endpointsWord = c0 | (c1 << 16u);
    if (c0 == c1)
    {
        return uint2(endpointsWord, 0u);
    }

    const int3 p0 = unpackRgb565To888(c0);
    const int3 p1 = unpackRgb565To888(c1);
    const int3 d = p1 - p0;
    const int lenSq = dot(d, d);
    uint indexBits = 0u;
    if (lenSq > 0)
    {
        const int t1 = lenSq;
        const int t2 = lenSq * 3;
        const int t3 = lenSq * 5;
        [unroll]
        for (uint i = 0u; i < 16u; ++i)
        {
            const int3 c = int3(texels[i].rgb);
            const int dot6 = dot(c - p0, d) * 6;
            const uint code = (dot6 < t2)
                ? ((dot6 < t1) ? 0u : 2u)
                : ((dot6 < t3) ? 3u : 1u);
            indexBits |= (code << (i * 2u));
        }
    }
    return uint2(endpointsWord, indexBits);
}

void appendBc4Code3Bit(uint idx, uint code, inout uint word0, inout uint word1)
{
    const uint c = code & 7u;
    const uint bitPos = 16u + idx * 3u;
    if (bitPos <= 29u)
    {
        word0 |= (c << bitPos);
    }
    else if (bitPos == 31u)
    {
        word0 |= ((c & 1u) << 31u);
        word1 |= (c >> 1u);
    }
    else
    {
        word1 |= (c << (bitPos - 32u));
    }
}

uint2 packBc4DescendingWords(uint vals[16], uint e0Hi, uint e1Lo, out int outSse)
{
    uint word0 = (e0Hi & 0xFFu) | ((e1Lo & 0xFFu) << 8u);
    uint word1 = 0u;
    outSse = 0;

    if (e0Hi <= e1Lo)
    {
        [unroll]
        for (uint i = 0u; i < 16u; ++i)
        {
            const int diff = int(vals[i]) - int(e0Hi);
            outSse += diff * diff;
        }
        return uint2(word0, word1);
    }

    const uint range = e0Hi - e1Lo;
    const uint recip = (7u * 65536u + (range >> 1u)) / range;
    static const uint kStepToCode[8] = { 0u, 2u, 3u, 4u, 5u, 6u, 7u, 1u };

    [unroll]
    for (uint i = 0u; i < 16u; ++i)
    {
        const uint v = vals[i];
        uint step = 0u;
        if (v >= e0Hi)
        {
            step = 0u;
        }
        else if (v <= e1Lo)
        {
            step = 7u;
        }
        else
        {
            step = min(((e0Hi - v) * recip + 32768u) >> 16u, 7u);
        }
        const uint code = kStepToCode[step];
        appendBc4Code3Bit(i, code, word0, word1);

        const int recon = int((uint(7u - step) * e0Hi + step * e1Lo + 3u) / 7u);
        const int err = int(v) - recon;
        outSse += err * err;
    }
    return uint2(word0, word1);
}

int bc3AlphaBand(int alpha)
{
    return (alpha >= 3 ? 1 : 0) + (alpha >= 4 ? 1 : 0) + (alpha >= 141 ? 1 : 0);
}

uint2 encodeBc4UnormChannelWords(uint vals[16], bool allowFaintAlphaAscending)
{
    uint minV = 255u;
    uint maxV = 0u;
    [unroll]
    for (uint i = 0u; i < 16u; ++i)
    {
        minV = min(minV, vals[i]);
        maxV = max(maxV, vals[i]);
    }
    if (maxV == minV)
    {
        return uint2(maxV | (minV << 8u), 0u);
    }

    int baseSse = 0;
    uint2 bestWords = packBc4DescendingWords(vals, maxV, minV, baseSse);
    int bestSse = baseSse;

    // Try 1/32 range inset when endpoints are not exact 0/255 boundaries (improves smooth normal/alpha gradients).
    const uint range = maxV - minV;
    const uint inset = range >> 5u;
    if (inset > 0u && minV > 0u && maxV < 255u && (maxV - inset) > (minV + inset))
    {
        int insetSse = 0;
        const uint2 insetWords = packBc4DescendingWords(vals, maxV - inset, minV + inset, insetSse);
        if (insetSse < bestSse)
        {
            bestSse = insetSse;
            bestWords = insetWords;
        }
    }

    // Phase 10 faint-alpha [4..18] ascending (low < high) exact-0/255 refinement.
)") + std::string(R"(
    if (allowFaintAlphaAscending && maxV == 255u && minV == 0u)
    {
        int low = 255;
        int high = 0;
        bool hasFaintAlpha = false;
        [unroll]
        for (uint i = 0u; i < 16u; ++i)
        {
            const int a = int(vals[i]);
            if (a > 0 && a < 255)
            {
                low = min(low, a);
                high = max(high, a);
                hasFaintAlpha = hasFaintAlpha || (a >= 4 && a <= 18);
            }
        }

        if (hasFaintAlpha && low <= high)
        {
            if (low == high)
            {
                if (high < 254) ++high;
                else if (low > 1) --low;
            }
            if (low < high)
            {
                const int kScale = 35;
                int ascPalette[8];
                ascPalette[0] = low * kScale;
                ascPalette[1] = high * kScale;
                ascPalette[2] = (4 * low + high) * 7;
                ascPalette[3] = (3 * low + 2 * high) * 7;
                ascPalette[4] = (2 * low + 3 * high) * 7;
                ascPalette[5] = (low + 4 * high) * 7;
                ascPalette[6] = 0;
                ascPalette[7] = 255 * kScale;

                uint ascWord0 = uint(low) | (uint(high) << 8u);
                uint ascWord1 = 0u;
                int stockSqErr = 0;
                int stockMaxErr = 0;
                int ascSqErr = 0;
                int ascMaxErr = 0;
                bool allValid = true;

                for (uint i = 0u; i < 16u; ++i)
                {
                    const int alpha = int(vals[i]);
                    const int band = bc3AlphaBand(alpha);
                    const int target = alpha * kScale;
                    int bestErr = 256 * kScale;
                    uint bestCode = 0u;

                    [unroll]
                    for (uint code = 0u; code < 8u; ++code)
                    {
                        const int entry = ascPalette[code];
                        if (bc3AlphaBand(entry / kScale) == band &&
                            bc3AlphaBand((entry + kScale - 1) / kScale) == band)
                        {
                            const int err = abs(target - entry);
                            if (err < bestErr)
                            {
                                bestErr = err;
                                bestCode = code;
                            }
                        }
                    }

                    if (bestErr == 256 * kScale)
                    {
                        allValid = false;
                        break;
                    }

                    const uint bitPos = 16u + i * 3u;
                    uint stockCode = 0u;
                    if (bitPos <= 29u)
                    {
                        stockCode = (bestWords.x >> bitPos) & 7u;
                    }
                    else if (bitPos == 31u)
                    {
                        stockCode = ((bestWords.x >> 31u) & 1u) | ((bestWords.y & 3u) << 1u);
                    }
                    else
                    {
                        stockCode = (bestWords.y >> (bitPos - 32u)) & 7u;
                    }

                    const int stockPalVal = (stockCode == 0u)
                        ? (255 * 35)
                        : ((stockCode == 1u) ? 0 : (255 * int(8u - stockCode) * 5));
                    const int stockErr = abs(target - stockPalVal);
                    stockSqErr += stockErr * stockErr;
                    stockMaxErr = max(stockMaxErr, stockErr);
                    ascSqErr += bestErr * bestErr;
                    ascMaxErr = max(ascMaxErr, bestErr);
                    appendBc4Code3Bit(i, bestCode, ascWord0, ascWord1);
                }

                if (allValid && ascSqErr <= stockSqErr && ascMaxErr <= stockMaxErr)
                {
                    bestWords = uint2(ascWord0, ascWord1);
                }
            }
        }
    }

    return bestWords;
}

[numthreads(8, 8, 1)]
void CSEncodeBc1Main(uint3 dtid : SV_DispatchThreadID)
{
    const uint mipW = (gSrcWidth != 0u) ? gSrcWidth : gDstWidth;
    const uint mipH = (gSrcHeight != 0u) ? gSrcHeight : gDstHeight;
    if (mipW == 0u || mipH == 0u)
    {
        return;
    }
    const uint blocksX = max(1u, (mipW + 3u) >> 2u);
    const uint blocksY = max(1u, (mipH + 3u) >> 2u);
    if (dtid.x >= blocksX || dtid.y >= blocksY)
    {
        return;
    }

    const uint srcRowPitch = (gPad2 != 0u) ? gPad2 : (mipW * 4u);
    const uint dstRowPitch = (gDstRowPitch != 0u) ? gDstRowPitch : (blocksX * 8u);
    uint4 texels[16];
    loadMipBlock4x4(dtid.x, dtid.y, mipW, mipH, srcRowPitch, texels);

    const bool weightBc1 = ((gModeFlags & 0x40u) == 0u) && ((gModeFlags & (0x04u | 0x08u)) != 0u);
    const uint2 bc1Words = encodeBc1ColorBlockWords(texels, weightBc1);
    const uint dstAddr = gDstByteOffset + dtid.y * dstRowPitch + dtid.x * 8u;
    uOutBlocks.Store2(dstAddr, bc1Words);
}

[numthreads(8, 8, 1)]
void CSEncodeBc3Main(uint3 dtid : SV_DispatchThreadID)
{
    const uint mipW = (gSrcWidth != 0u) ? gSrcWidth : gDstWidth;
    const uint mipH = (gSrcHeight != 0u) ? gSrcHeight : gDstHeight;
    if (mipW == 0u || mipH == 0u)
    {
        return;
    }
    const uint blocksX = max(1u, (mipW + 3u) >> 2u);
    const uint blocksY = max(1u, (mipH + 3u) >> 2u);
    if (dtid.x >= blocksX || dtid.y >= blocksY)
    {
        return;
    }

    const uint srcRowPitch = (gPad2 != 0u) ? gPad2 : (mipW * 4u);
    const uint dstRowPitch = (gDstRowPitch != 0u) ? gDstRowPitch : (blocksX * 16u);
    uint4 texels[16];
    loadMipBlock4x4(dtid.x, dtid.y, mipW, mipH, srcRowPitch, texels);

    uint alphaVals[16];
    uint minA = 255u;
    uint maxA = 0u;
    const bool hasZeroAlphaNonBlack = ((gModeFlags & 0x40u) != 0u);
    [unroll]
    for (uint i = 0u; i < 16u; ++i)
    {
        alphaVals[i] = texels[i].a;
        minA = min(minA, texels[i].a);
        maxA = max(maxA, texels[i].a);
    }

    const bool allowFaintAsc = (gModeFlags & 0x80u) == 0u;
    const uint2 alphaWords = encodeBc4UnormChannelWords(alphaVals, allowFaintAsc);

    // Exclude a==0 texels unless 0x40u explicitly preserves zero-alpha non-black RGB (emissive/none modes).
    const bool weightColorByAlpha = !hasZeroAlphaNonBlack && (((gModeFlags & (0x04u | 0x08u)) != 0u) || (minA < 255u && maxA > 0u));
    const uint2 colorWords = encodeBc1ColorBlockWords(texels, weightColorByAlpha || hasZeroAlphaNonBlack);

    const uint dstAddr = gDstByteOffset + dtid.y * dstRowPitch + dtid.x * 16u;
    uOutBlocks.Store4(dstAddr, uint4(alphaWords.x, alphaWords.y, colorWords.x, colorWords.y));
}

[numthreads(8, 8, 1)]
void CSEncodeBc5Main(uint3 dtid : SV_DispatchThreadID)
{
    const uint mipW = (gSrcWidth != 0u) ? gSrcWidth : gDstWidth;
    const uint mipH = (gSrcHeight != 0u) ? gSrcHeight : gDstHeight;
    if (mipW == 0u || mipH == 0u)
    {
        return;
    }
    const uint blocksX = max(1u, (mipW + 3u) >> 2u);
    const uint blocksY = max(1u, (mipH + 3u) >> 2u);
    if (dtid.x >= blocksX || dtid.y >= blocksY)
    {
        return;
    }

    const uint srcRowPitch = (gPad2 != 0u) ? gPad2 : (mipW * 4u);
    const uint dstRowPitch = (gDstRowPitch != 0u) ? gDstRowPitch : (blocksX * 16u);
    uint4 texels[16];
    loadMipBlock4x4(dtid.x, dtid.y, mipW, mipH, srcRowPitch, texels);

    const bool swizzleAg = (gModeFlags & 0x200u) != 0u;
    uint ch0Vals[16];
    uint ch1Vals[16];
    [unroll]
    for (uint i = 0u; i < 16u; ++i)
    {
        ch0Vals[i] = swizzleAg ? texels[i].a : texels[i].r;
        ch1Vals[i] = texels[i].g;
    }

    const uint2 ch0Words = encodeBc4UnormChannelWords(ch0Vals, false);
    const uint2 ch1Words = encodeBc4UnormChannelWords(ch1Vals, false);

    const uint dstAddr = gDstByteOffset + dtid.y * dstRowPitch + dtid.x * 16u;
    uOutBlocks.Store4(dstAddr, uint4(ch0Words.x, ch0Words.y, ch1Words.x, ch1Words.y));
}
)") + std::string(R"(
void bc7WriteBits(inout uint4 blk, inout uint bitPos, uint val, uint numBits)
{
    const uint masked = val & ((1u << numBits) - 1u);
    const uint w = bitPos >> 5u;
    const uint b = bitPos & 31u;
    if (w == 0u) blk.x |= (masked << b);
    else if (w == 1u) blk.y |= (masked << b);
    else if (w == 2u) blk.z |= (masked << b);
    else blk.w |= (masked << b);
    if (b + numBits > 32u)
    {
        const uint spill = masked >> (32u - b);
        if (w == 0u) blk.y |= spill;
        else if (w == 1u) blk.z |= spill;
        else if (w == 2u) blk.w |= spill;
    }
    bitPos += numBits;
}

uint4 encodeBc7Mode6BlockWords(uint4 texels[16], bool opaqueAlpha, bool ignoreZeroAlphaRgb, out int outSse)
{
    static const int kWeights4[16] = { 0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64 };
    int4 sum = int4(0, 0, 0, 0);
    [unroll]
    for (uint iSum = 0u; iSum < 16u; ++iSum)
    {
        sum += int4(texels[iSum]);
    }
    const int4 avg = (sum + 8) >> 4;

    int4 dir = int4(0, 0, 0, 0);
    int maxDistSq = -1;
    [unroll]
    for (uint iDir = 0u; iDir < 16u; ++iDir)
    {
        int4 delta = int4(texels[iDir]) - avg;
        if (opaqueAlpha) delta.a = 0;
        const int dSq = dot(delta, delta);
        if (dSq > maxDistSq)
        {
            maxDistSq = dSq;
            dir = delta;
        }
    }

    int4 e0 = avg;
    int4 e1 = avg;
    if (maxDistSq > 0)
    {
        int minProj = 0x7FFFFFFF;
        int maxProj = -0x7FFFFFFF;
        [unroll]
        for (uint iExt = 0u; iExt < 16u; ++iExt)
        {
            int4 c = int4(texels[iExt]);
            if (opaqueAlpha) c.a = 255;
            const int proj = dot(c - avg, dir);
            if (proj < minProj) { minProj = proj; e0 = c; }
            if (proj > maxProj) { maxProj = proj; e1 = c; }
        }
    }
    if (opaqueAlpha)
    {
        e0.a = 255;
        e1.a = 255;
    }

    uint4 bestQ0 = uint4(0u, 0u, 0u, 0u);
    uint4 bestQ1 = uint4(0u, 0u, 0u, 0u);
    uint bestP0 = 1u;
    uint bestP1 = 1u;
    uint bestIdx[16];
    [unroll]
    for (uint iInit = 0u; iInit < 16u; ++iInit) bestIdx[iInit] = 0u;
    int bestSse = 0x7FFFFFFF;

    const uint pStart = opaqueAlpha ? 3u : 0u;
    for (uint pMask = pStart; pMask < 4u; ++pMask)
    {
        const uint p0 = pMask & 1u;
        const uint p1 = (pMask >> 1u) & 1u;
        const uint4 q0 = uint4(clamp((e0 - int(p0) + 1) >> 1, 0, 127));
        const uint4 q1 = uint4(clamp((e1 - int(p1) + 1) >> 1, 0, 127));
        const int4 c0 = int4((q0 << 1u) | p0);
        const int4 c1 = int4((q1 << 1u) | p1);
        const int4 d = c1 - c0;
        const int lenSq = dot(d, d);

        uint curIdx[16];
        int curSse = 0;
        [unroll]
        for (uint iPix = 0u; iPix < 16u; ++iPix)
        {
            const int4 c = int4(texels[iPix]);
            uint idx = 0u;
            if (lenSq > 0)
            {
                const int proj = dot(c - c0, d);
                idx = uint(clamp((proj * 15 + (lenSq >> 1)) / lenSq, 0, 15));
            }
            curIdx[iPix] = idx;
            const int w = kWeights4[idx];
            const int4 recon = (c0 * (64 - w) + c1 * w + 32) >> 6;
            const int4 err = c - recon;
            curSse += (ignoreZeroAlphaRgb && texels[iPix].a == 0u)
                ? ((dot(err.rgb, err.rgb) >> 3) + err.a * err.a)
                : dot(err, err);
        }
        if (curSse < bestSse)
        {
            bestSse = curSse;
            bestQ0 = q0;
            bestQ1 = q1;
            bestP0 = p0;
            bestP1 = p1;
            [unroll]
            for (uint iCopy = 0u; iCopy < 16u; ++iCopy) bestIdx[iCopy] = curIdx[iCopy];
        }
    }

    if (bestIdx[0] >= 8u)
    {
        const uint4 tq = bestQ0; bestQ0 = bestQ1; bestQ1 = tq;
        const uint tp = bestP0; bestP0 = bestP1; bestP1 = tp;
        [unroll]
        for (uint iFlip = 0u; iFlip < 16u; ++iFlip) bestIdx[iFlip] = 15u - bestIdx[iFlip];
    }

    uint4 blk = uint4(0u, 0u, 0u, 0u);
    uint bitPos = 0u;
    bc7WriteBits(blk, bitPos, 0x40u, 7u);
    bc7WriteBits(blk, bitPos, bestQ0.r, 7u);
    bc7WriteBits(blk, bitPos, bestQ1.r, 7u);
    bc7WriteBits(blk, bitPos, bestQ0.g, 7u);
    bc7WriteBits(blk, bitPos, bestQ1.g, 7u);
    bc7WriteBits(blk, bitPos, bestQ0.b, 7u);
    bc7WriteBits(blk, bitPos, bestQ1.b, 7u);
    bc7WriteBits(blk, bitPos, bestQ0.a, 7u);
    bc7WriteBits(blk, bitPos, bestQ1.a, 7u);
    bc7WriteBits(blk, bitPos, bestP0, 1u);
    bc7WriteBits(blk, bitPos, bestP1, 1u);
    bc7WriteBits(blk, bitPos, bestIdx[0], 3u);
    [unroll]
    for (uint iOut = 1u; iOut < 16u; ++iOut)
    {
        bc7WriteBits(blk, bitPos, bestIdx[iOut], 4u);
    }
    outSse = bestSse;
    return blk;
}

uint4 encodeBc7Mode1BlockWords(uint4 texels[16], out int outSse)
{
    static const int kWeights3[8] = { 0, 9, 18, 27, 37, 46, 55, 64 };
    static const uint kPartIds[8] = { 0u, 1u, 2u, 3u, 4u, 13u, 14u, 15u };
    static const uint kPartMasks[8] = {
        0xCCCCu, 0x8888u, 0xEEEEu, 0xECC8u, 0xCC88u, 0xFF00u, 0xFFF0u, 0xF000u
    };

    uint bestPartId = 0u;
    uint bestPartMask = 0xCCCCu;
    uint3 bestQ[4];
    bestQ[0] = uint3(0u, 0u, 0u);
    bestQ[1] = uint3(0u, 0u, 0u);
    bestQ[2] = uint3(0u, 0u, 0u);
    bestQ[3] = uint3(0u, 0u, 0u);
    uint bestP[2] = { 0u, 0u };
    uint bestIdx[16];
    [unroll]
    for (uint iBestInit = 0u; iBestInit < 16u; ++iBestInit) bestIdx[iBestInit] = 0u;
    int bestTotalSse = 0x7FFFFFFF;

    for (uint pi = 0u; pi < 8u; ++pi)
    {
        const uint pMask = kPartMasks[pi];
        uint3 subQ0[2];
        uint3 subQ1[2];
        uint subP[2] = { 0u, 0u };
        uint subIdx[16];
        [unroll]
        for (uint iSubInit = 0u; iSubInit < 16u; ++iSubInit) subIdx[iSubInit] = 0u;
        int totalSse = 0;

        [unroll]
        for (uint s = 0u; s < 2u; ++s)
        {
            int3 sum = int3(0, 0, 0);
            int cnt = 0;
            [unroll]
            for (uint iSum = 0u; iSum < 16u; ++iSum)
            {
                if (((pMask >> iSum) & 1u) == s)
                {
                    sum += int3(texels[iSum].rgb);
                    ++cnt;
                }
            }
            const int3 avg = (cnt > 0) ? ((sum + (cnt >> 1)) / cnt) : int3(0, 0, 0);
            int3 dir = int3(0, 0, 0);
            int maxDistSq = -1;
            [unroll]
            for (uint iDir = 0u; iDir < 16u; ++iDir)
            {
                if (((pMask >> iDir) & 1u) == s)
                {
                    const int3 delta = int3(texels[iDir].rgb) - avg;
                    const int dSq = dot(delta, delta);
                    if (dSq > maxDistSq) { maxDistSq = dSq; dir = delta; }
                }
            }
            int3 e0 = avg;
            int3 e1 = avg;
            if (maxDistSq > 0)
            {
                int minProj = 0x7FFFFFFF;
                int maxProj = -0x7FFFFFFF;
                [unroll]
                for (uint iExt = 0u; iExt < 16u; ++iExt)
                {
                    if (((pMask >> iExt) & 1u) == s)
                    {
                        const int3 c = int3(texels[iExt].rgb);
                        const int proj = dot(c - avg, dir);
                        if (proj < minProj) { minProj = proj; e0 = c; }
                        if (proj > maxProj) { maxProj = proj; e1 = c; }
                    }
                }
            }

            uint3 sBestQ0 = uint3(0u, 0u, 0u);
            uint3 sBestQ1 = uint3(0u, 0u, 0u);
            uint sBestP = 0u;
            int sBestSse = 0x7FFFFFFF;
            uint sBestIdx[16];
            [unroll]
            for (uint iSbInit = 0u; iSbInit < 16u; ++iSbInit) sBestIdx[iSbInit] = 0u;

            for (uint p = 0u; p < 2u; ++p)
            {
                const uint3 q0 = uint3(clamp((e0 - int(p) * 2 + 2) >> 2, 0, 63));
                const uint3 q1 = uint3(clamp((e1 - int(p) * 2 + 2) >> 2, 0, 63));
                const uint3 v7_0 = (q0 << 1u) | p;
                const uint3 v7_1 = (q1 << 1u) | p;
                const int3 c0 = int3((v7_0 << 1u) | (v7_0 >> 6u));
                const int3 c1 = int3((v7_1 << 1u) | (v7_1 >> 6u));
                const int3 d = c1 - c0;
                const int lenSq = dot(d, d);

                uint curIdx[16];
                int curSse = 0;
                [unroll]
                for (uint iPix = 0u; iPix < 16u; ++iPix)
                {
                    curIdx[iPix] = 0u;
                    if (((pMask >> iPix) & 1u) == s)
                    {
                        const int3 c = int3(texels[iPix].rgb);
                        uint idx = 0u;
                        if (lenSq > 0)
                        {
                            const int proj = dot(c - c0, d);
                            idx = uint(clamp((proj * 7 + (lenSq >> 1)) / lenSq, 0, 7));
                        }
                        curIdx[iPix] = idx;
                        const int w = kWeights3[idx];
                        const int3 recon = (c0 * (64 - w) + c1 * w + 32) >> 6;
                        const int3 err = c - recon;
                        curSse += dot(err, err);
                    }
                }
                if (curSse < sBestSse)
                {
                    sBestSse = curSse;
                    sBestQ0 = q0;
                    sBestQ1 = q1;
                    sBestP = p;
                    [unroll]
                    for (uint iScopy = 0u; iScopy < 16u; ++iScopy) sBestIdx[iScopy] = curIdx[iScopy];
                }
            }

            const uint anchor = (s == 0u) ? 0u : 15u;
            if (sBestIdx[anchor] >= 4u)
            {
                const uint3 tq = sBestQ0; sBestQ0 = sBestQ1; sBestQ1 = tq;
                [unroll]
                for (uint iSflip = 0u; iSflip < 16u; ++iSflip)
                {
                    if (((pMask >> iSflip) & 1u) == s)
                    {
                        sBestIdx[iSflip] = 7u - sBestIdx[iSflip];
                    }
                }
            }
            subQ0[s] = sBestQ0;
            subQ1[s] = sBestQ1;
            subP[s] = sBestP;
            [unroll]
            for (uint iSwrite = 0u; iSwrite < 16u; ++iSwrite)
            {
                if (((pMask >> iSwrite) & 1u) == s) subIdx[iSwrite] = sBestIdx[iSwrite];
            }
            totalSse += sBestSse;
        }

        if (totalSse < bestTotalSse)
        {
            bestTotalSse = totalSse;
            bestPartId = kPartIds[pi];
            bestPartMask = pMask;
            bestQ[0] = subQ0[0];
            bestQ[1] = subQ1[0];
            bestQ[2] = subQ0[1];
            bestQ[3] = subQ1[1];
            bestP[0] = subP[0];
            bestP[1] = subP[1];
            [unroll]
            for (uint iBcopy = 0u; iBcopy < 16u; ++iBcopy) bestIdx[iBcopy] = subIdx[iBcopy];
        }
    }

    uint4 blk = uint4(0u, 0u, 0u, 0u);
    uint bitPos = 0u;
    bc7WriteBits(blk, bitPos, 0x02u, 2u);
    bc7WriteBits(blk, bitPos, bestPartId, 6u);
    bc7WriteBits(blk, bitPos, bestQ[0].r, 6u);
    bc7WriteBits(blk, bitPos, bestQ[1].r, 6u);
    bc7WriteBits(blk, bitPos, bestQ[2].r, 6u);
    bc7WriteBits(blk, bitPos, bestQ[3].r, 6u);
    bc7WriteBits(blk, bitPos, bestQ[0].g, 6u);
    bc7WriteBits(blk, bitPos, bestQ[1].g, 6u);
    bc7WriteBits(blk, bitPos, bestQ[2].g, 6u);
    bc7WriteBits(blk, bitPos, bestQ[3].g, 6u);
    bc7WriteBits(blk, bitPos, bestQ[0].b, 6u);
    bc7WriteBits(blk, bitPos, bestQ[1].b, 6u);
    bc7WriteBits(blk, bitPos, bestQ[2].b, 6u);
    bc7WriteBits(blk, bitPos, bestQ[3].b, 6u);
    bc7WriteBits(blk, bitPos, bestP[0], 1u);
    bc7WriteBits(blk, bitPos, bestP[1], 1u);
    [unroll]
    for (uint iOut = 0u; iOut < 16u; ++iOut)
    {
        const uint nBits = (iOut == 0u || iOut == 15u) ? 2u : 3u;
        bc7WriteBits(blk, bitPos, bestIdx[iOut], nBits);
    }
    (void)bestPartMask;
    outSse = bestTotalSse;
    return blk;
}
)") + std::string(R"(
uint4 encodeBc7Mode5BlockWords(uint4 texels[16], bool ignoreZeroAlphaRgb, out int outSse)
{
    static const int kWeights2[4] = { 0, 21, 43, 64 };
    int3 sumRgb = int3(0, 0, 0);
    int visCount = 0;
    uint minA = 255u;
    uint maxA = 0u;
    [unroll]
    for (uint i = 0u; i < 16u; ++i)
    {
        const uint a = texels[i].a;
        minA = min(minA, a);
        maxA = max(maxA, a);
        if (!ignoreZeroAlphaRgb || a > 0u)
        {
            sumRgb += int3(texels[i].rgb);
            ++visCount;
        }
    }
    const bool useVisMask = ignoreZeroAlphaRgb && (visCount > 0);
    if (!useVisMask)
    {
        sumRgb = int3(0, 0, 0);
        [unroll]
        for (uint iAll = 0u; iAll < 16u; ++iAll) sumRgb += int3(texels[iAll].rgb);
        visCount = 16;
    }
    const int3 avgRgb = (sumRgb + (visCount >> 1)) / max(visCount, 1);

    int3 dir = int3(0, 0, 0);
    int maxDistSq = -1;
    [unroll]
    for (uint iDir = 0u; iDir < 16u; ++iDir)
    {
        if (useVisMask && texels[iDir].a == 0u) continue;
        const int3 delta = int3(texels[iDir].rgb) - avgRgb;
        const int dSq = dot(delta, delta);
        if (dSq > maxDistSq) { maxDistSq = dSq; dir = delta; }
    }

    int3 e0 = avgRgb;
    int3 e1 = avgRgb;
    if (maxDistSq > 0)
    {
        int minProj = 0x7FFFFFFF;
        int maxProj = -0x7FFFFFFF;
        [unroll]
        for (uint iExt = 0u; iExt < 16u; ++iExt)
        {
            if (useVisMask && texels[iExt].a == 0u) continue;
            const int3 c = int3(texels[iExt].rgb);
            const int proj = dot(c - avgRgb, dir);
            if (proj < minProj) { minProj = proj; e0 = c; }
            if (proj > maxProj) { maxProj = proj; e1 = c; }
        }
    }

    uint3 q0 = uint3(clamp((e0 * 127 + 127) / 255, 0, 127));
    uint3 q1 = uint3(clamp((e1 * 127 + 127) / 255, 0, 127));
    const int3 c0 = int3((q0 << 1u) | (q0 >> 6u));
    const int3 c1 = int3((q1 << 1u) | (q1 >> 6u));
    const int3 dRgb = c1 - c0;
    const int lenSqRgb = dot(dRgb, dRgb);

    uint a0 = minA;
    uint a1 = maxA;
    const int dA = int(a1) - int(a0);

    uint colorIdx[16];
    uint alphaIdx[16];
    int totalSse = 0;
    [unroll]
    for (uint iPix = 0u; iPix < 16u; ++iPix)
    {
        const int3 cRgb = int3(texels[iPix].rgb);
        uint ci = 0u;
        if (lenSqRgb > 0)
        {
            const int proj = max(dot(cRgb - c0, dRgb), 0);
            ci = uint(clamp((proj * 3 + (lenSqRgb >> 1)) / lenSqRgb, 0, 3));
        }
        colorIdx[iPix] = ci;
        const int wRgb = kWeights2[ci];
        const int3 reconRgb = (c0 * (64 - wRgb) + c1 * wRgb + 32) >> 6;
        const int3 errRgb = cRgb - reconRgb;
        const int errRgbSq = dot(errRgb, errRgb);

        const int cA = int(texels[iPix].a);
        uint ai = 0u;
        if (dA > 0)
        {
            ai = uint(clamp(((cA - int(a0)) * 3 + (dA >> 1)) / dA, 0, 3));
        }
        alphaIdx[iPix] = ai;
        const int wA = kWeights2[ai];
        const int reconA = (int(a0) * (64 - wA) + int(a1) * wA + 32) >> 6;
        const int errA = cA - reconA;

        totalSse += (ignoreZeroAlphaRgb && texels[iPix].a == 0u)
            ? ((errRgbSq >> 3) + errA * errA)
            : (errRgbSq + errA * errA);
    }

    if (colorIdx[0] >= 2u)
    {
        const uint3 tq = q0; q0 = q1; q1 = tq;
        [unroll]
        for (uint iFlipC = 0u; iFlipC < 16u; ++iFlipC) colorIdx[iFlipC] = 3u - colorIdx[iFlipC];
    }
    if (alphaIdx[0] >= 2u)
    {
        const uint ta = a0; a0 = a1; a1 = ta;
        [unroll]
        for (uint iFlipA = 0u; iFlipA < 16u; ++iFlipA) alphaIdx[iFlipA] = 3u - alphaIdx[iFlipA];
    }

    uint4 blk = uint4(0u, 0u, 0u, 0u);
    uint bitPos = 0u;
    bc7WriteBits(blk, bitPos, 0x20u, 6u);
    bc7WriteBits(blk, bitPos, 0u, 2u);
    bc7WriteBits(blk, bitPos, q0.r, 7u);
    bc7WriteBits(blk, bitPos, q1.r, 7u);
    bc7WriteBits(blk, bitPos, q0.g, 7u);
    bc7WriteBits(blk, bitPos, q1.g, 7u);
    bc7WriteBits(blk, bitPos, q0.b, 7u);
    bc7WriteBits(blk, bitPos, q1.b, 7u);
    bc7WriteBits(blk, bitPos, a0, 8u);
    bc7WriteBits(blk, bitPos, a1, 8u);
    bc7WriteBits(blk, bitPos, colorIdx[0], 1u);
    [unroll]
    for (uint iOutC = 1u; iOutC < 16u; ++iOutC)
    {
        bc7WriteBits(blk, bitPos, colorIdx[iOutC], 2u);
    }
    bc7WriteBits(blk, bitPos, alphaIdx[0], 1u);
    [unroll]
    for (uint iOutA = 1u; iOutA < 16u; ++iOutA)
    {
        bc7WriteBits(blk, bitPos, alphaIdx[iOutA], 2u);
    }
    outSse = totalSse;
    return blk;
}

[numthreads(8, 8, 1)]
void CSBcnEncodeBc7Main(uint3 dtid : SV_DispatchThreadID)
{
    const uint mipW = (gSrcWidth != 0u) ? gSrcWidth : gDstWidth;
    const uint mipH = (gSrcHeight != 0u) ? gSrcHeight : gDstHeight;
    if (mipW == 0u || mipH == 0u)
    {
        return;
    }
    const uint blocksX = max(1u, (mipW + 3u) >> 2u);
    const uint blocksY = max(1u, (mipH + 3u) >> 2u);
    if (dtid.x >= blocksX || dtid.y >= blocksY)
    {
        return;
    }

    const uint srcRowPitch = (gPad2 != 0u) ? gPad2 : (mipW * 4u);
    const uint dstRowPitch = (gDstRowPitch != 0u) ? gDstRowPitch : (blocksX * 16u);
    uint4 texels[16];
    loadMipBlock4x4(dtid.x, dtid.y, mipW, mipH, srcRowPitch, texels);

    uint minA = 255u;
    [unroll]
    for (uint i = 0u; i < 16u; ++i)
    {
        minA = min(minA, texels[i].a);
    }

    int mode6Sse = 0;
    const bool opaqueBlock = (minA == 255u);
    const bool ignoreZeroAlphaRgb = !opaqueBlock && ((gModeFlags & 0x40u) == 0u);
    uint4 bestWords = encodeBc7Mode6BlockWords(texels, opaqueBlock, ignoreZeroAlphaRgb, mode6Sse);
    if (opaqueBlock)
    {
        int mode1Sse = 0;
        const uint4 mode1Words = encodeBc7Mode1BlockWords(texels, mode1Sse);
        if (mode1Sse < mode6Sse)
        {
            bestWords = mode1Words;
        }
    }
    else
    {
        int mode5Sse = 0;
        const uint4 mode5Words = encodeBc7Mode5BlockWords(texels, ignoreZeroAlphaRgb, mode5Sse);
        if (mode5Sse < mode6Sse)
        {
            bestWords = mode5Words;
        }
    }

    const uint dstAddr = gDstByteOffset + dtid.y * dstRowPitch + dtid.x * 16u;
    uOutBlocks.Store4(dstAddr, bestWords);
}
)");
    return kGpuBcnMipAndCompressComputeHlsl.c_str();
}

const char* firedodoGetDxrOmmBakeHlsl() noexcept
{
    static const char* const kDxrOmmBakeHlsl = R"(
// Wildfire R157 (Path Tracing Steg 3A): GPU 4-state Opacity Micromap (OMM) baker at subdivision level 3
// (64 micro-triangles per base triangle, 16 bytes OC1_4_STATE per triangle) using the exact DirectX 12 /
// Khronos space-filling bird-curve barycentric indexing and conservative 15-point + coarse-mip sampling.
cbuffer DxrOmmBakePushCB : register(b0, space0)
{
    uint  uSrvHeapFrameBase;
    uint  uTexSlot;
    uint  uSamplerAndFlags;   // bits 0..2 = samplerIdx, bit 3 = authoredPbrMask (ignore vertAlpha)
    uint  uFirstIndex;
    int   uBaseVertex;
    uint  uTriCount;
    uint  uRawOutByteOffset;  // 128-byte aligned offset into gOmmRawOut
    uint  uDescOutItemOffset; // element offset into gOmmDescOut (8 bytes per D3D12_RAYTRACING_OPACITY_MICROMAP_DESC)
    float uUvScaleX;
    float uUvScaleY;
    float uCutoff;
    float uBaseAlpha;
};

ByteAddressBuffer   gStaticVb   : register(t0, space0);
ByteAddressBuffer   gStaticIb   : register(t1, space0);
RWByteAddressBuffer gOmmRawOut  : register(u0, space0);
RWByteAddressBuffer gOmmDescOut : register(u1, space0);

uint ommBaryToCurveIdx(float u, float v, uint level)
{
    u = saturate(u);
    v = saturate(v);
    const uint n = 1u << level;
    const float fu = u * float(n);
    const float fv = v * float(n);
    uint iu = min(uint(fu), n - 1u);
    uint iv = min(uint(fv), n - 1u);
    const float uf = fu - float(iu);
    const float vf = fv - float(iv);
    const uint iuv = iu + iv;
    if (iuv >= n)
    {
        iu -= (iuv - n + 1u);
    }
    uint iw = ~(iu + iv);
    if ((uf + vf) >= 1.0f && iuv < (n - 1u))
    {
        --iw;
    }
    uint b0 = ~(iu ^ iw) & (n - 1u);
    const uint t = (iu ^ iv) & b0;
    uint f = t;
    f ^= (f >> 1u);
    f ^= (f >> 2u);
    f ^= (f >> 4u);
    f ^= (f >> 8u);
    uint b1 = ((f ^ iu) & ~b0) | t;

    b0 = (b0 | (b0 << 8u)) & 0x00FF00FFu;
    b0 = (b0 | (b0 << 4u)) & 0x0F0F0F0Fu;
    b0 = (b0 | (b0 << 2u)) & 0x33333333u;
    b0 = (b0 | (b0 << 1u)) & 0x55555555u;
    b1 = (b1 | (b1 << 8u)) & 0x00FF00FFu;
    b1 = (b1 | (b1 << 4u)) & 0x0F0F0F0Fu;
    b1 = (b1 | (b1 << 2u)) & 0x33333333u;
    b1 = (b1 | (b1 << 1u)) & 0x55555555u;
    return b0 | (b1 << 1u);
}

groupshared uint gsOmmWords[4];

[numthreads(64, 1, 1)]
void CSDxrOmmBakeMain(uint3 gid : SV_GroupID, uint3 gtid : SV_GroupThreadID)
{
    const uint triIdx = gid.x;
    if (triIdx >= uTriCount)
    {
        return;
    }
    const uint lane = gtid.x;
    if (lane < 4u)
    {
        gsOmmWords[lane] = 0u;
    }
    GroupMemoryBarrierWithGroupSync();

    uint3 idx;
    if (uFirstIndex == 0xFFFFFFFFu)
    {
        const uint bv = uint(max(uBaseVertex, 0)) + triIdx * 3u;
        idx = uint3(bv, bv + 1u, bv + 2u);
    }
    else
    {
        const uint ibOff = (uFirstIndex + triIdx * 3u) * 4u;
        const uint3 raw = gStaticIb.Load3(ibOff);
        idx = uint3(
            uint(max(int(raw.x) + uBaseVertex, 0)),
            uint(max(int(raw.y) + uBaseVertex, 0)),
            uint(max(int(raw.z) + uBaseVertex, 0)));
    }

    const float2 uvScale = float2(uUvScaleX, uUvScaleY);
    const float2 uv0 = asfloat(gStaticVb.Load2(idx.x * 36u + 24u)) * uvScale;
    const float2 uv1 = asfloat(gStaticVb.Load2(idx.y * 36u + 24u)) * uvScale;
    const float2 uv2 = asfloat(gStaticVb.Load2(idx.z * 36u + 24u)) * uvScale;
    const float a0 = float((gStaticVb.Load(idx.x * 36u + 32u) >> 24u) & 0xFFu) * (1.0f / 255.0f);
    const float a1 = float((gStaticVb.Load(idx.y * 36u + 32u) >> 24u) & 0xFFu) * (1.0f / 255.0f);
    const float a2 = float((gStaticVb.Load(idx.z * 36u + 32u) >> 24u) & 0xFFu) * (1.0f / 255.0f);

    // Wildfire Phase 3A: Adaptive subdivision level (level 2 = 16 micro-tris / 4B per tri for 4K..16K tri meshes;
    // level 3 = 64 micro-tris / 16B per tri for <= 4K tri meshes).
    const uint subdivLevel = clamp((uSamplerAndFlags >> 4u) & 0xFu, 2u, 3u);
    const bool isLevel2 = (subdivLevel == 2u);
    const uint activeLanes = isLevel2 ? 16u : 64u;
    const uint wordsPerTri = isLevel2 ? 1u : 4u;
    const uint bytesPerTri = wordsPerTri * 4u;

    if (lane < activeLanes)
    {
        const uint gridN = isLevel2 ? 4u : 8u;
        const uint gx = isLevel2 ? (lane & 3u) : (lane & 7u);
        const uint gy = isLevel2 ? (lane >> 2u) : (lane >> 3u);
        const bool isDown = ((gx + gy) >= gridN);
        const uint iu = isDown ? (gridN - 1u - gx) : gx;
        const uint iv = isDown ? (gridN - 1u - gy) : gy;
        const float invN = isLevel2 ? 0.25f : 0.125f;
        float2 b0;
        float2 b1;
        float2 b2;
        if (!isDown)
        {
            b0 = float2(float(iu) * invN,      float(iv) * invN);
            b1 = float2(float(iu + 1u) * invN, float(iv) * invN);
            b2 = float2(float(iu) * invN,      float(iv + 1u) * invN);
        }
        else
        {
            b0 = float2(float(iu + 1u) * invN, float(iv) * invN);
            b1 = float2(float(iu + 1u) * invN, float(iv + 1u) * invN);
            b2 = float2(float(iu) * invN,      float(iv + 1u) * invN);
        }
        const float2 bC = (b0 + b1 + b2) * (1.0f / 3.0f);

        const uint dxrSamplerBankBase = min(uSrvHeapFrameBase >> 15u, 2u) * 16u;
        Texture2D<float4> albedoTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(uTexSlot, 32767u))];
        SamplerState samp = SamplerDescriptorHeap[NonUniformResourceIndex(dxrSamplerBankBase + (uSamplerAndFlags & 7u))];

        uint texW = 1u;
        uint texH = 1u;
        uint texLevels = 1u;
        albedoTex.GetDimensions(0u, texW, texH, texLevels);

        const float2 pUv0 = uv0 * (1.0f - b0.x - b0.y) + uv1 * b0.x + uv2 * b0.y;
        const float2 pUv1 = uv0 * (1.0f - b1.x - b1.y) + uv1 * b1.x + uv2 * b1.y;
        const float2 pUv2 = uv0 * (1.0f - b2.x - b2.y) + uv1 * b2.x + uv2 * b2.y;
        const float2 pUvC = (pUv0 + pUv1 + pUv2) * (1.0f / 3.0f);

        const float2 uvSpan = max(abs(pUv1 - pUv0), max(abs(pUv2 - pUv0), abs(pUv2 - pUv1))) * float2(float(texW), float(texH));
        const float maxSpanTexels = max(uvSpan.x, uvSpan.y);

        float minA = 1e9f;
        float maxA = -1e9f;
        float cenA = 1.0f;
        [unroll]
        for (uint ka = 0u; ka <= 4u; ++ka)
        {
            for (uint kb = 0u; kb <= (4u - ka); ++kb)
            {
                const float f1 = float(ka) * 0.25f;
                const float f2 = float(kb) * 0.25f;
                const float f0 = 1.0f - f1 - f2;
                const float2 bP = b0 * f0 + b1 * f1 + b2 * f2;
                const float w1 = bP.x;
                const float w2 = bP.y;
                const float w0 = 1.0f - w1 - w2;
                const float2 sUv = uv0 * w0 + uv1 * w1 + uv2 * w2;
                const float vA = a0 * w0 + a1 * w1 + a2 * w2;
                const float effA = albedoTex.SampleLevel(samp, sUv, 0.0f).a * uBaseAlpha * vA;
                minA = min(minA, effA);
                maxA = max(maxA, effA);
            }
        }
        {
            const float w1 = bC.x;
            const float w2 = bC.y;
            const float w0 = 1.0f - w1 - w2;
            const float vA = a0 * w0 + a1 * w1 + a2 * w2;
            cenA = albedoTex.SampleLevel(samp, pUvC, 0.0f).a * uBaseAlpha * vA;
            minA = min(minA, cenA);
            maxA = max(maxA, cenA);
        }

        bool coarseSafeTransparent = (maxSpanTexels <= 8.5f);
        bool coarseSafeOpaque = (maxSpanTexels <= 8.5f);
        if (!coarseSafeTransparent && texLevels > 1u)
        {
            const float maxMip = float(texLevels - 1u);
            const float coarseLod = clamp(log2(max(maxSpanTexels * 0.5f, 1.0f)), 0.0f, maxMip);
            const float c0 = albedoTex.SampleLevel(samp, pUv0, coarseLod).a;
            const float c1 = albedoTex.SampleLevel(samp, pUv1, coarseLod).a;
            const float c2 = albedoTex.SampleLevel(samp, pUv2, coarseLod).a;
            const float cC = albedoTex.SampleLevel(samp, pUvC, coarseLod).a;
            const float maxCoarseTexA = max(max(c0, c1), max(c2, cC));
            const float minCoarseTexA = min(min(c0, c1), min(c2, cC));
            coarseSafeTransparent = (maxCoarseTexA <= 0.02f);
            coarseSafeOpaque = (minCoarseTexA >= 0.98f);
        }

        // Phase 2 (OMM): Match baker deadband to evaluateDxrCandidateAlphaCoverage's soft band [0.72c, 1.28c]
        // so soft-edge micro-triangles stay UNKNOWN instead of being hard-baked to 0/1.
        const float softLo = uCutoff * 0.72f;
        const float softHi = max(min(uCutoff * 1.28f, 0.98f), softLo + 0.04f);
        uint state = (cenA < uCutoff) ? 2u : 3u;
        if (maxA <= softLo && coarseSafeTransparent)
        {
            state = 0u; // TRANSPARENT
        }
        else if (minA >= softHi && coarseSafeOpaque)
        {
            state = 1u; // OPAQUE
        }

        const uint curveIdx = ommBaryToCurveIdx(bC.x, bC.y, subdivLevel);
        InterlockedOr(gsOmmWords[curveIdx >> 4u], state << ((curveIdx & 15u) * 2u));
    }
    GroupMemoryBarrierWithGroupSync();

    if (lane < wordsPerTri)
    {
        gOmmRawOut.Store(uRawOutByteOffset + triIdx * bytesPerTri + lane * 4u, gsOmmWords[lane]);
    }
    if (lane == 0u)
    {
        // D3D12_RAYTRACING_OPACITY_MICROMAP_DESC: { UINT ByteOffset; UINT16 SubdivisionLevel; UINT16 Format(OC1_4_STATE=2); }
        gOmmDescOut.Store2((uDescOutItemOffset + triIdx) * 8u, uint2(triIdx * bytesPerTri, subdivLevel | (2u << 16u)));
    }
}
)";
    return kDxrOmmBakeHlsl;
}

const char* firedodoGetDxrNrcTrainHlsl() noexcept
{
    static const std::string kDxrNrcTrainHlsl = std::string(R"(
// ============================================================================
// Wildfire Phase 2 (Neural Radiance Cache - SM 6.6 Online Training + AdamW)
// Clean standalone Root Signature (12 root constants + 4 Root UAVs, zero bindless slots).
// Structured for drop-in SM 6.10 dx::linalg Cooperative Vector acceleration once exposed.
// ============================================================================
cbuffer DxrNrcTrainPushCB : register(b0, space0)
{
    uint  uBatchIdx;      // 0 .. uNumBatches - 1
    uint  uNumBatches;    // 2 (steady) or 4 (warmup)
    uint  uTotalStep;     // monotonically increasing Adam step (>= 1)
    uint  uFlags;         // bit 0 = INIT_RESET, bit 1 = CLEAR_COUNTER_ONLY
    float uSunDirX;
    float uSunDirY;
    float uSunDirZ;
    float uLrScale;       // 1.0 steady, 1.5 warmup / EEP fast-adapt
    float uEmaAlpha;      // 0.10 steady, 0.45 warmup
    uint  uMaxSamples;    // 16384
    uint  uTotalPairs;    // 197508 (900 MLP pairs + 6 * 32768 hash pairs)
    uint  uSeed;          // deterministic init seed
};

RWStructuredBuffer<uint4>  gNrcSamples    : register(u0, space0);
RWStructuredBuffer<uint>   gNrcInfer      : register(u1, space0);
RWStructuredBuffer<float4> gNrcTrainState : register(u2, space0);
RWStructuredBuffer<int>    gNrcGrad       : register(u3, space0);

uint nrcTrainHashCoord(int3 c, uint lv)
{
    uint h = (asuint(c.x) * 73856093u) ^ (asuint(c.y) * 19349663u) ^ (asuint(c.z) * 83492791u) ^ (lv * 2654435761u);
    h ^= (h >> 15u);
    return h & 32767u;
}

uint nrcTrainPackHalf2(float a, float b)
{
    return (f32tof16(a) & 0xFFFFu) | ((f32tof16(b) & 0xFFFFu) << 16u);
}

float2 nrcTrainUnpackHalf2(uint u)
{
    return float2(f16tof32(u & 0xFFFFu), f16tof32(u >> 16u));
}

float3 nrcTrainUnpackOctN32(uint packed)
{
    const float2 e = float2(float(packed & 0xFFFFu), float(packed >> 16u)) * (2.0f / 65535.0f) - 1.0f;
    float3 n = float3(e.x, e.y, 1.0f - abs(e.x) - abs(e.y));
    if (n.z < 0.0f)
    {
        const float t = -n.z;
        n.x += (n.x >= 0.0f) ? -t : t;
        n.y += (n.y >= 0.0f) ? -t : t;
    }
    const float lenSq = dot(n, n);
    return (lenSq > 1e-8f) ? (n * rsqrt(lenSq)) : float3(0.0f, 0.0f, 1.0f);
}

float nrcTrainRandSigned(uint idx, uint seed)
{
    uint h = idx * 747796405u + seed * 2891336453u + 1013904223u;
    h = ((h >> ((h >> 28u) + 4u)) ^ h) * 277803737u;
    h ^= (h >> 22u);
    return float(h & 0x00FFFFFFu) * (2.0f / 16777215.0f) - 1.0f;
}

void nrcTrainTetraSimplex(
    float3 pos,
    float invCellSize,
    out int3 c0,
    out int3 i1,
    out int3 i2,
    out float4 w)
{
    const float3 gp = pos * invCellSize;
    c0 = int3(floor(gp));
    const float3 f = gp - float3(c0);
    if (f.x >= f.y)
    {
        if (f.y >= f.z)
        {
            i1 = int3(1, 0, 0); i2 = int3(1, 1, 0);
            w = float4(1.0f - f.x, f.x - f.y, f.y - f.z, f.z);
        }
        else if (f.x >= f.z)
        {
            i1 = int3(1, 0, 0); i2 = int3(1, 0, 1);
            w = float4(1.0f - f.x, f.x - f.z, f.z - f.y, f.y);
        }
        else
        {
            i1 = int3(0, 0, 1); i2 = int3(1, 0, 1);
            w = float4(1.0f - f.z, f.z - f.x, f.x - f.y, f.y);
        }
    }
    else
    {
        if (f.x >= f.z)
        {
            i1 = int3(0, 1, 0); i2 = int3(1, 1, 0);
            w = float4(1.0f - f.y, f.y - f.x, f.x - f.z, f.z);
        }
        else if (f.y >= f.z)
        {
            i1 = int3(0, 1, 0); i2 = int3(0, 1, 1);
            w = float4(1.0f - f.y, f.y - f.z, f.z - f.x, f.x);
        }
        else
        {
            i1 = int3(0, 0, 1); i2 = int3(0, 1, 1);
            w = float4(1.0f - f.z, f.z - f.y, f.y - f.x, f.x);
        }
    }
}

float2 nrcLoadTrainPair(uint pairIdx)
{
    return gNrcTrainState[pairIdx * 2u].xy;
}

float2 nrcTrainLookupHashLevel(float3 pos, uint lv, float invCellSize)
{
    int3 c0; int3 i1; int3 i2; float4 w;
    nrcTrainTetraSimplex(pos, invCellSize, c0, i1, i2, w);
    const uint base = 900u + lv * 32768u;
    const float2 v0 = nrcLoadTrainPair(base + nrcTrainHashCoord(c0, lv));
    const float2 v1 = nrcLoadTrainPair(base + nrcTrainHashCoord(c0 + i1, lv));
    const float2 v2 = nrcLoadTrainPair(base + nrcTrainHashCoord(c0 + i2, lv));
    const float2 v3 = nrcLoadTrainPair(base + nrcTrainHashCoord(c0 + int3(1, 1, 1), lv));
    return v0 * w.x + v1 * w.y + v2 * w.z + v3 * w.w;
}

void nrcTrainScatterHashLevel(float3 pos, uint lv, float invCellSize, float2 dFeat)
{
    if (!all(isfinite(dFeat)))
    {
        return;
    }
    int3 c0; int3 i1; int3 i2; float4 w;
    nrcTrainTetraSimplex(pos, invCellSize, c0, i1, i2, w);
    const uint base = 900u + lv * 32768u;
    const uint slots[4] = {
        base + nrcTrainHashCoord(c0, lv),
        base + nrcTrainHashCoord(c0 + i1, lv),
        base + nrcTrainHashCoord(c0 + i2, lv),
        base + nrcTrainHashCoord(c0 + int3(1, 1, 1), lv)
    };
    const float ws[4] = { w.x, w.y, w.z, w.w };
    [unroll]
    for (uint ci = 0u; ci < 4u; ++ci)
    {
        const float2 g = clamp(dFeat * ws[ci], float2(-8.0f, -8.0f), float2(8.0f, 8.0f));
        const int q0 = int(g.x * 65536.0f);
        const int q1 = int(g.y * 65536.0f);
        if (q0 != 0) InterlockedAdd(gNrcGrad[slots[ci] * 2u + 0u], q0);
        if (q1 != 0) InterlockedAdd(gNrcGrad[slots[ci] * 2u + 1u], q1);
    }
}

void nrcAccumMlpGradPair(uint pairIdx, float g0, float g1)
{
    const float s0 = WaveActiveSum(g0);
    const float s1 = WaveActiveSum(g1);
    if (WaveIsFirstLane())
    {
        const int q0 = int(clamp(s0 * 1048576.0f, -16777215.0f, 16777215.0f));
        const int q1 = int(clamp(s1 * 1048576.0f, -16777215.0f, 16777215.0f));
        if (q0 != 0) InterlockedAdd(gNrcGrad[pairIdx * 2u + 0u], q0);
        if (q1 != 0) InterlockedAdd(gNrcGrad[pairIdx * 2u + 1u], q1);
    }
}
)") + std::string(R"(
[numthreads(128, 1, 1)]
void CSDxrNrcTrainGradMain(uint3 dtid : SV_DispatchThreadID)
{
    const uint totalSamples = min(gNrcSamples[0].x, uMaxSamples);
    const uint numBatches = max(uNumBatches, 1u);
    if (totalSamples < 64u)
    {
        return;
    }
    const uint sampleIdx = dtid.x * numBatches + uBatchIdx;
    const bool active = (sampleIdx < totalSamples);
    if (!WaveActiveAnyTrue(active))
    {
        return;
    }

    const uint batchSamples = max((totalSamples + numBatches - 1u) / numBatches, 1u);
    const float invBatch = rcp(float(max(batchSamples, 64u)));
    const float hashGradNorm = rcp(max(sqrt(float(batchSamples)) * 0.25f, 8.0f));

    float3 pHash = float3(0.0f, 0.0f, 0.0f);
    float2 xPair[8];
    [unroll]
    for (uint xi = 0u; xi < 8u; ++xi)
    {
        xPair[xi] = float2(0.0f, 0.0f);
    }
    float targetOut[6] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };

    if (active)
    {
        const uint4 s0 = gNrcSamples[1u + sampleIdx * 2u];
        const uint4 s1 = gNrcSamples[2u + sampleIdx * 2u];
        const float3 worldPos = float3(asfloat(s0.x), asfloat(s0.y), asfloat(s0.z));
        const float3 worldN = nrcTrainUnpackOctN32(s0.w);
        pHash = worldPos + worldN * 0.05f;

        xPair[0] = nrcTrainLookupHashLevel(pHash, 0u, 5.0f);
        xPair[1] = nrcTrainLookupHashLevel(pHash, 1u, 2.5f);
        xPair[2] = nrcTrainLookupHashLevel(pHash, 2u, 1.25f);
        xPair[3] = nrcTrainLookupHashLevel(pHash, 3u, 0.625f);
        xPair[4] = nrcTrainLookupHashLevel(pHash, 4u, 0.3125f);
        xPair[5] = nrcTrainLookupHashLevel(pHash, 5u, 0.15625f);
        xPair[6] = worldN.xy;
        xPair[7] = float2(worldN.z, max(dot(worldN, float3(uSunDirX, uSunDirY, uSunDirZ)), 0.0f));

        const float2 t0 = nrcTrainUnpackHalf2(s1.x);
        const float2 t1 = nrcTrainUnpackHalf2(s1.y);
        const float2 t2 = nrcTrainUnpackHalf2(s1.z);
        targetOut[0] = clamp(t0.x, 0.0f, 4.0f);
        targetOut[1] = clamp(t0.y, 0.0f, 4.0f);
        targetOut[2] = clamp(t1.x, 0.0f, 4.0f);
        targetOut[3] = clamp(t1.y, 0.0f, 6.0f);
        targetOut[4] = clamp(t2.x, 0.0f, 6.0f);
        targetOut[5] = clamp(t2.y, 0.0f, 6.0f);
    }

    // Forward Layer 0 (16 -> 32)
    float2 h0[16];
    [loop]
    for (uint p0 = 0u; p0 < 16u; ++p0)
    {
        float2 hp = float2(0.0f, 0.0f);
        if (active)
        {
            const float2 b0 = nrcLoadTrainPair(256u + p0);
            float a0 = b0.x;
            float a1 = b0.y;
            const uint row0 = (p0 * 2u) * 8u;
            const uint row1 = row0 + 8u;
            [unroll]
            for (uint c = 0u; c < 8u; ++c)
            {
                a0 += dot(nrcLoadTrainPair(row0 + c), xPair[c]);
                a1 += dot(nrcLoadTrainPair(row1 + c), xPair[c]);
            }
            hp = float2((a0 > 0.0f) ? a0 : (0.05f * a0), (a1 > 0.0f) ? a1 : (0.05f * a1));
        }
        h0[p0] = hp;
    }

    // Forward Layer 1 (32 -> 32)
    float2 h1[16];
    [loop]
    for (uint p1 = 0u; p1 < 16u; ++p1)
    {
        float2 hp = float2(0.0f, 0.0f);
        if (active)
        {
            const float2 b1 = nrcLoadTrainPair(784u + p1);
            float a0 = b1.x;
            float a1 = b1.y;
            const uint row0 = 272u + (p1 * 2u) * 16u;
            const uint row1 = row0 + 16u;
            [unroll]
            for (uint c = 0u; c < 16u; ++c)
            {
                a0 += dot(nrcLoadTrainPair(row0 + c), h0[c]);
                a1 += dot(nrcLoadTrainPair(row1 + c), h0[c]);
            }
            hp = float2((a0 > 0.0f) ? a0 : (0.05f * a0), (a1 > 0.0f) ? a1 : (0.05f * a1));
        }
        h1[p1] = hp;
    }

    // Forward Layer 2 (32 -> 6) + Relative L2 Loss Gradient
    float dz2[6] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
    if (active)
    {
        const float2 b20 = nrcLoadTrainPair(896u);
        const float2 b21 = nrcLoadTrainPair(897u);
        const float2 b22 = nrcLoadTrainPair(898u);
        const float b2Arr[6] = { b20.x, b20.y, b21.x, b21.y, b22.x, b22.y };
        [unroll]
        for (uint k = 0u; k < 6u; ++k)
        {
            float z = b2Arr[k];
            const uint row = 800u + k * 16u;
            [unroll]
            for (uint c = 0u; c < 16u; ++c)
            {
                z += dot(nrcLoadTrainPair(row + c), h1[c]);
            }
            const float r = sqrt(z * z + 1e-4f);
            const float y = 0.5f * (z + r);
            const float dyDz = 0.5f * (1.0f + z * rcp(r));
            // Relative L2 loss (Muller et al. 2021): balances dark midnight (0.01) and daylight (2.0).
            // Do NOT clamp per-sample at +-10 before batch averaging (that biases sparse dark-room
            // illumination ~15x too dark); keep only a wide finite safety bound here and clamp the
            // averaged mini-batch gradient at +-10 inside CSDxrNrcTrainOptMain.
            const float dLdy = clamp((2.0f * (y - targetOut[k])) * rcp(y * y + 0.01f), -500.0f, 500.0f);
            dz2[k] = isfinite(dLdy * dyDz) ? (dLdy * dyDz) : 0.0f;
        }
    }

    // Backward Layer 2 -> b2, W2, dh1
    nrcAccumMlpGradPair(896u, dz2[0] * invBatch, dz2[1] * invBatch);
    nrcAccumMlpGradPair(897u, dz2[2] * invBatch, dz2[3] * invBatch);
    nrcAccumMlpGradPair(898u, dz2[4] * invBatch, dz2[5] * invBatch);

    float2 dh1[16];
    [unroll]
    for (uint ci = 0u; ci < 16u; ++ci)
    {
        dh1[ci] = float2(0.0f, 0.0f);
    }
    [loop]
    for (uint k2 = 0u; k2 < 6u; ++k2)
    {
        const float gK = dz2[k2];
        const float gKNorm = gK * invBatch;
        const uint row = 800u + k2 * 16u;
        [loop]
        for (uint c = 0u; c < 16u; ++c)
        {
            const float2 w2 = nrcLoadTrainPair(row + c);
            nrcAccumMlpGradPair(row + c, gKNorm * h1[c].x, gKNorm * h1[c].y);
            dh1[c] += w2 * gK;
        }
    }

    // Backward Layer 1 -> b1, W1, dh0
    float2 dh0[16];
    [unroll]
    for (uint ci0 = 0u; ci0 < 16u; ++ci0)
    {
        dh0[ci0] = float2(0.0f, 0.0f);
    }
    [loop]
    for (uint p1b = 0u; p1b < 16u; ++p1b)
    {
        const float2 dz1p = active
            ? float2(
                dh1[p1b].x * ((h1[p1b].x > 0.0f) ? 1.0f : 0.05f),
                dh1[p1b].y * ((h1[p1b].y > 0.0f) ? 1.0f : 0.05f))
            : float2(0.0f, 0.0f);
        nrcAccumMlpGradPair(784u + p1b, dz1p.x * invBatch, dz1p.y * invBatch);
        const uint rowA = 272u + (p1b * 2u) * 16u;
        const uint rowB = rowA + 16u;
        const float gAN = dz1p.x * invBatch;
        const float gBN = dz1p.y * invBatch;
        [loop]
        for (uint c = 0u; c < 16u; ++c)
        {
            const float2 wA = nrcLoadTrainPair(rowA + c);
            const float2 wB = nrcLoadTrainPair(rowB + c);
            nrcAccumMlpGradPair(rowA + c, gAN * h0[c].x, gAN * h0[c].y);
            nrcAccumMlpGradPair(rowB + c, gBN * h0[c].x, gBN * h0[c].y);
            dh0[c] += wA * dz1p.x + wB * dz1p.y;
        }
    }

    // Backward Layer 0 -> b0, W0, dxHash[0..5]
    float2 dxHash[6];
    [unroll]
    for (uint li = 0u; li < 6u; ++li)
    {
        dxHash[li] = float2(0.0f, 0.0f);
    }
    [loop]
    for (uint p0b = 0u; p0b < 16u; ++p0b)
    {
        const float2 dz0p = active
            ? float2(
                dh0[p0b].x * ((h0[p0b].x > 0.0f) ? 1.0f : 0.05f),
                dh0[p0b].y * ((h0[p0b].y > 0.0f) ? 1.0f : 0.05f))
            : float2(0.0f, 0.0f);
        nrcAccumMlpGradPair(256u + p0b, dz0p.x * invBatch, dz0p.y * invBatch);
        const uint rowA = (p0b * 2u) * 8u;
        const uint rowB = rowA + 8u;
        const float gAN = dz0p.x * invBatch;
        const float gBN = dz0p.y * invBatch;
        [unroll]
        for (uint c = 0u; c < 8u; ++c)
        {
            const float2 wA = nrcLoadTrainPair(rowA + c);
            const float2 wB = nrcLoadTrainPair(rowB + c);
            nrcAccumMlpGradPair(rowA + c, gAN * xPair[c].x, gAN * xPair[c].y);
            nrcAccumMlpGradPair(rowB + c, gBN * xPair[c].x, gBN * xPair[c].y);
            if (c < 6u)
            {
                dxHash[c] += wA * dz0p.x + wB * dz0p.y;
            }
        }
    }

    if (active)
    {
        nrcTrainScatterHashLevel(pHash, 0u, 5.0f,     dxHash[0] * hashGradNorm);
        nrcTrainScatterHashLevel(pHash, 1u, 2.5f,     dxHash[1] * hashGradNorm);
        nrcTrainScatterHashLevel(pHash, 2u, 1.25f,    dxHash[2] * hashGradNorm);
        nrcTrainScatterHashLevel(pHash, 3u, 0.625f,   dxHash[3] * hashGradNorm);
        nrcTrainScatterHashLevel(pHash, 4u, 0.3125f,  dxHash[4] * hashGradNorm);
        nrcTrainScatterHashLevel(pHash, 5u, 0.15625f, dxHash[5] * hashGradNorm);
    }
}

[numthreads(256, 1, 1)]
void CSDxrNrcTrainOptMain(uint3 dtid : SV_DispatchThreadID)
{
    const uint pairIdx = dtid.x;
    if ((uFlags & 2u) != 0u)
    {
        if (pairIdx == 0u)
        {
            gNrcSamples[0].x = 0u;
            gNrcSamples[0].y = uTotalStep;
        }
        return;
    }
    if (pairIdx >= uTotalPairs)
    {
        return;
    }

    if ((uFlags & 1u) != 0u)
    {
        float p0 = 0.0f;
        float p1 = 0.0f;
        if (pairIdx < 256u)
        {
            // W0 (16 -> 32): He init
            p0 = nrcTrainRandSigned(pairIdx * 2u + 0u, uSeed) * 0.30f;
            p1 = nrcTrainRandSigned(pairIdx * 2u + 1u, uSeed) * 0.30f;
        }
        else if (pairIdx < 272u)
        {
            // b0
            p0 = 0.0f; p1 = 0.0f;
        }
        else if (pairIdx < 784u)
        {
            // W1 (32 -> 32): He init
            p0 = nrcTrainRandSigned(pairIdx * 2u + 0u, uSeed) * 0.21f;
            p1 = nrcTrainRandSigned(pairIdx * 2u + 1u, uSeed) * 0.21f;
        }
        else if (pairIdx < 800u)
        {
            // b1
            p0 = 0.0f; p1 = 0.0f;
        }
        else if (pairIdx < 896u)
        {
            // W2 (32 -> 6)
            p0 = nrcTrainRandSigned(pairIdx * 2u + 0u, uSeed) * 0.08f;
            p1 = nrcTrainRandSigned(pairIdx * 2u + 1u, uSeed) * 0.08f;
        }
        else if (pairIdx < 899u)
        {
            // b2: gentle positive start for smooth-ReLU gradient flow
            p0 = 0.05f; p1 = 0.05f;
        }
        else if (pairIdx >= 900u)
        {
            // Instant-NGP small hash feature init [-0.002, +0.002]
            p0 = nrcTrainRandSigned(pairIdx * 2u + 0u, uSeed) * 0.002f;
            p1 = nrcTrainRandSigned(pairIdx * 2u + 1u, uSeed) * 0.002f;
        }
        gNrcTrainState[pairIdx * 2u + 0u] = float4(p0, p1, p0, p1);
        gNrcTrainState[pairIdx * 2u + 1u] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        gNrcGrad[pairIdx * 2u + 0u] = 0;
        gNrcGrad[pairIdx * 2u + 1u] = 0;
        gNrcInfer[pairIdx] = nrcTrainPackHalf2(p0, p1);
        if (pairIdx == 0u)
        {
            gNrcSamples[0] = uint4(0u, 0u, 0u, 0u);
        }
        return;
    }

    const int gInt0 = gNrcGrad[pairIdx * 2u + 0u];
    const int gInt1 = gNrcGrad[pairIdx * 2u + 1u];
    if (gInt0 != 0) gNrcGrad[pairIdx * 2u + 0u] = 0;
    if (gInt1 != 0) gNrcGrad[pairIdx * 2u + 1u] = 0;

    if (pairIdx == 899u || gNrcSamples[0].x < 64u)
    {
        return;
    }

    const bool isMlp = (pairIdx < 900u);
    if (!isMlp && gInt0 == 0 && gInt1 == 0)
    {
        // Sparse hash cell untouched by this mini-batch: gently settle EMA toward param if lagging.
        float4 stA = gNrcTrainState[pairIdx * 2u + 0u];
        if (max(abs(stA.z - stA.x), abs(stA.w - stA.y)) > 2e-4f)
        {
            const float emaA = saturate(uEmaAlpha * 0.5f);
            stA.zw = lerp(stA.zw, stA.xy, emaA);
            gNrcTrainState[pairIdx * 2u + 0u] = stA;
            gNrcInfer[pairIdx] = nrcTrainPackHalf2(stA.z, stA.w);
        }
        return;
    }

    float4 stA = gNrcTrainState[pairIdx * 2u + 0u];
    float4 stB = gNrcTrainState[pairIdx * 2u + 1u];
    const float invFixed = isMlp ? (1.0f / 1048576.0f) : (1.0f / 65536.0f);
    float2 grad = float2(float(gInt0), float(gInt1)) * invFixed;
    grad = all(isfinite(grad)) ? clamp(grad, float2(-10.0f, -10.0f), float2(10.0f, 10.0f)) : float2(0.0f, 0.0f);

    const float beta1 = 0.9f;
    const float beta2 = 0.99f;
    const float stepF = float(max(uTotalStep, 1u));
    const float bc1 = rcp(max(1.0f - pow(beta1, min(stepF, 200.0f)), 1e-4f));
    const float bc2 = rcp(max(1.0f - pow(beta2, min(stepF, 500.0f)), 1e-4f));
    const float lr = (isMlp ? 0.010f : 0.025f) * max(uLrScale, 0.1f);
    const float wd = 1e-4f;
    const float bound = isMlp ? 4.0f : 2.5f;

    float2 m = lerp(stB.xy, grad, 1.0f - beta1);
    float2 v = lerp(stB.zw, grad * grad, 1.0f - beta2);
    const float2 mHat = m * bc1;
    const float2 vHat = max(v * bc2, float2(0.0f, 0.0f));
    float2 param = stA.xy * (1.0f - lr * wd) - lr * mHat * rsqrt(vHat + 1e-6f);
    param = all(isfinite(param)) ? clamp(param, float2(-bound, -bound), float2(bound, bound)) : stA.xy;

    const float emaA = clamp(uEmaAlpha, 0.02f, 1.0f);
    float2 ema = lerp(stA.zw, param, emaA);
    ema = all(isfinite(ema)) ? clamp(ema, float2(-bound, -bound), float2(bound, bound)) : param;

    gNrcTrainState[pairIdx * 2u + 0u] = float4(param.x, param.y, ema.x, ema.y);
    gNrcTrainState[pairIdx * 2u + 1u] = float4(m.x, m.y, v.x, v.y);
    gNrcInfer[pairIdx] = nrcTrainPackHalf2(ema.x, ema.y);
}
)");
    return kDxrNrcTrainHlsl.c_str();
}
