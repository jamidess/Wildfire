// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_shaders_dxr_bcn.cpp
 * @brief Embedded HLSL shader sources for DXR raytracing, denoise, HDR reflection composite, and GPU BCn compression (M1 split)
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_cutover_internal.h"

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
};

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
    if (meta.vbArenaKind == 2u)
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

float4 sampleDxrHitAlbedoAndNormal(
    uint instId,
    uint primIdx,
    float2 barycentrics,
    float3x4 objToWorld,
    float sampleMipLod,
    out float3 outWorldNormal,
    out float outRoughness,
    out float outOrmMetalScale,
    out float3 outEmissiveTexRgb)
{
    outWorldNormal = float3(0.0f, 0.0f, 1.0f);
    outRoughness = 0.5f;
    outOrmMetalScale = 1.0f;
    outEmissiveTexRgb = float3(1.0f, 1.0f, 1.0f);
    if (instId >= uInstanceCount)
    {
        return float4(0.75f, 0.75f, 0.75f, 1.0f);
    }

    const FiredodoGpuInstanceMetaV1 meta = gInstanceMeta[instId];
    const uint3 tri = loadDxrTriangleIndices(meta, primIdx);
    const DxrVertexAttr v0 = loadDxrVertex(meta.vbArenaKind, tri.x);
    const DxrVertexAttr v1 = loadDxrVertex(meta.vbArenaKind, tri.y);
    const DxrVertexAttr v2 = loadDxrVertex(meta.vbArenaKind, tri.z);

    const float w1 = barycentrics.x;
    const float w2 = barycentrics.y;
    const float w0 = 1.0f - w1 - w2;

    float2 hitUv = applyDxrInstanceTexUv(meta, v0.uv * w0 + v1.uv * w1 + v2.uv * w2);

    const float4 vertCol = v0.color * w0 + v1.color * w1 + v2.color * w2;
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
    // on DXR secondary hits (handles both BC5 2-channel and RGB normal maps via .xy * 2 - 1 + sqrt Z).
    if ((meta.samplerHeapIdx & 0x80000000u) != 0u)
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
            Texture2D<float4> ormTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(meta.ormHeapIdx, 32767u))];
            const float4 ormVal = ormTex.SampleLevel(samp, hitUv, safeMipLod);
            outRoughness = saturate(outRoughness * ormVal.g);
            outOrmMetalScale = saturate(ormVal.b);
        }
        else if ((meta.materialFlags & 4096u) != 0u)
        {
            outRoughness = clamp(outRoughness, 0.08f, 0.85f);
            outOrmMetalScale = 0.0f;
        }
    }

    const bool authoredPbrMask = (meta.materialFlags & 65536u) != 0u;
    const float outAlpha = authoredPbrMask
        ? (texCol.a * meta.baseColor.a)
        : (texCol.a * meta.baseColor.a * vertCol.a);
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

bool sampleDxrCandidateAlphaAndCutoff(
    uint instId,
    uint primIdx,
    float2 barycentrics,
    float mipLod,
    out float outAlpha,
    out float outCutoff)
{
    outAlpha = 1.0f;
    outCutoff = 0.0f;
    if (instId >= uInstanceCount)
    {
        return false;
    }
    const FiredodoGpuInstanceMetaV1 meta = gInstanceMeta[instId];
    outCutoff = meta.uvScaleAndCutoff.z;
    if (outCutoff <= 0.0f)
    {
        return false;
    }
    // Round 56 (ARCH C12): lightweight alpha-only candidate path (skips normal transform,
    // ORM texture fetch, and sRGB-to-linear pow while preserving bit-equivalent alpha test).
    const uint3 tri = loadDxrTriangleIndices(meta, primIdx);
    float2 uv0 = float2(0.0f, 0.0f); float a0 = 1.0f;
    float2 uv1 = float2(0.0f, 0.0f); float a1 = 1.0f;
    float2 uv2 = float2(0.0f, 0.0f); float a2 = 1.0f;
    loadDxrVertexUvAndAlpha(meta.vbArenaKind, tri.x, uv0, a0);
    loadDxrVertexUvAndAlpha(meta.vbArenaKind, tri.y, uv1, a1);
    loadDxrVertexUvAndAlpha(meta.vbArenaKind, tri.z, uv2, a2);

    const float w1 = barycentrics.x;
    const float w2 = barycentrics.y;
    const float w0 = 1.0f - w1 - w2;
    float2 hitUv = applyDxrInstanceTexUv(meta, uv0 * w0 + uv1 * w1 + uv2 * w2);

    const uint dxrSamplerBankBase = min(uSrvHeapFrameBase >> 15u, 2u) * 16u;
    Texture2D<float4> albedoTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(meta.baseColorHeapIdx, 32767u))];
    SamplerState samp = SamplerDescriptorHeap[NonUniformResourceIndex(dxrSamplerBankBase + (meta.samplerHeapIdx & 7u))];
    const float texAlpha = albedoTex.SampleLevel(samp, hitUv, mipLod).a;

    const bool authoredPbrMask = (meta.materialFlags & 65536u) != 0u;
    const float vertAlpha = a0 * w0 + a1 * w1 + a2 * w2;
    outAlpha = authoredPbrMask
        ? (texAlpha * meta.baseColor.a)
        : (texAlpha * meta.baseColor.a * vertAlpha);
    return true;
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
    if (!sampleDxrCandidateAlphaAndCutoff(instId, primIdx, barycentrics, 0.0f, outAlpha, cutoff))
    {
        return true;
    }
    if ((gInstanceMeta[instId].materialFlags & 524288u) != 0u)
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
    if (!sampleDxrCandidateAlphaAndCutoff(instId, primIdx, barycentrics, mipLod, outAlpha, cutoff))
    {
        return 1.0f;
    }
    if ((gInstanceMeta[instId].materialFlags & 524288u) != 0u)
    {
        return saturate(outAlpha);
    }
    const float lo = cutoff * 0.72f;
    const float hi = max(min(cutoff * 1.28f, 0.98f), lo + 0.04f);
    return smoothstep(lo, hi, outAlpha);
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
float traceDxrPunctualShadowVis(
    float3 origin,
    float3 dir,
    float lightDist,
    float emitterClearance,
    uint maxAlphaSteps,
    float2 jitterXi = float2(0.5f, 0.5f),
    float emitterRadiusM = 0.0f,
    bool useSecOmm = false)
{
    const float backoff = (emitterClearance > 0.01f)
        ? emitterClearance
        : clamp(lightDist * 0.03f, 0.06f, 0.16f);
    if (lightDist <= max(backoff + 0.03f, 0.05f))
    {
        return 1.0f;
    }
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
        const float jLen = length(jitterTarget);
        if (jLen > 1e-4f)
        {
            rayDir = jitterTarget / jLen;
            rayMaxT = max(jLen - backoff, 0.02f);
        }
    }
    RayDesc ray;
    ray.Origin = origin;
    ray.Direction = rayDir;
    ray.TMin = 0.015f;
    ray.TMax = rayMaxT;

    FIREDODO_RAYQUERY rq;
    const uint punctualRayFlags =
        RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH |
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
    uint dimSalt = 2u)
{
    StructuredBuffer<DxrGpuPunctualLight> gDxrPunctualLights = ResourceDescriptorHeap[uSrvHeapFrameBase + 8212u];
    uint pLightCount = 0u;
    uint pLightStride = 0u;
    gDxrPunctualLights.GetDimensions(pLightCount, pLightStride);
    const uint lightSpan = (uDxrRestirParams0.x > 0.5f)
        ? min(pLightCount, min(uint(uDxrRestirParams0.x + 0.5f), 128u))
        : min(pLightCount, maxLights);
    if (lightSpan == 0u)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const uint activeCount = (uDxrSoftShadowParams.z > 0.5f)
        ? min(uint(uDxrSoftShadowParams.z + 0.5f), lightSpan)
        : lightSpan;

    const bool traceSecShadow = ((uDxrFlags.z & 4u) != 0u);
    const float3 hitCamRel = hitWorldPos - uDxrCameraOriginAndRoughCut.xyz;
    if (!traceSecShadow)
    {
        float3 accum = float3(0.0f, 0.0f, 0.0f);
        const uint pLoopCount = min(lightSpan, maxLights);
        [loop]
        for (uint li = 0u; li < pLoopCount; ++li)
        {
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
            const float normD2 = saturate(distSq * rcp(max(radSq, 1e-8f)));
            const float win = 1.0f - normD2;
            const float dAtten = (win * win) * rcp(1.0f + clamp(colFall.w, 0.0f, 4.0f) * normD2 * 2.75f);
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

    // I12c: Shadowed RIS across ALL active lights (up to 128): scan exhaustively when <=32 active
    // lights sit in a compact span (<=48 slots, avoiding unnecessary RIS variance from empty slot holes),
    // otherwise stratified 32-candidate RIS across lightSpan.
    const bool fullScan = (lightSpan <= 32u) || (activeCount <= 32u && lightSpan <= 48u);
    const uint candCount = fullScan ? lightSpan : 32u;
    const float invSourceScale = fullScan ? 1.0f : (float(lightSpan) / 32.0f);
    uint rng = (px.x * 1973u) ^ (px.y * 9277u) ^ (frameIdx * 26699u) ^ (dimSalt * 747796405u) ^ 0x9E3779B9u;
    float wSum = 0.0f;
    float winPdf = 0.0f;
    float3 winRad = float3(0.0f, 0.0f, 0.0f);
    float3 winDir = float3(0.0f, 0.0f, 1.0f);
    float winDist = 0.0f;
    float winClear = 0.0f;

    [loop]
    for (uint ci = 0u; ci < candCount; ++ci)
    {
        rng = rng * 747796405u + 2891336453u;
        const uint rh = ((rng >> ((rng >> 28u) + 4u)) ^ rng) * 277803737u;
        const uint rOut = (rh >> 22u) ^ rh;
        const uint li = fullScan
            ? ci
            : min((ci * lightSpan + (rOut % lightSpan)) / candCount, lightSpan - 1u);

        const DxrGpuPunctualLight ltSec = gDxrPunctualLights[li];
        const float4 posRad = ltSec.posCamRelAndRadius;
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
        const float4 colFall = ltSec.colorLinearAndFalloff;
        const float normD2 = saturate(distSq * rcp(max(radSq, 1e-8f)));
        const float win = 1.0f - normD2;
        const float dAtten = (win * win) * rcp(1.0f + clamp(colFall.w, 0.0f, 4.0f) * normD2 * 2.75f);
        float sAtten = 1.0f;
        const uint secProjCode = uint(max(ltSec.projParams.w, 0.0f) + 0.5f);
        if ((secProjCode & 1u) != 0u)
        {
            const float3 secSpotDir = normalize(ltSec.spotDirAndCosCutoff.xyz);
            const float4 pClip = mul(ltSec.worldCamRelToProjUvClip, float4(hitCamRel, 1.0f));
            if (pClip.w <= 1e-5f || dot(-Lp, secSpotDir) <= 0.0f) { continue; }
            const float2 pUv = pClip.xy * rcp(pClip.w);
            if (pUv.x <= 0.0f || pUv.x >= 1.0f || pUv.y <= 0.0f || pUv.y >= 1.0f) { continue; }
            const float2 b2 = min(pUv, 1.0f - pUv);
            sAtten = smoothstep(0.0f, 0.025f, min(b2.x, b2.y));
        }
        else if (ltSec.spotDirAndCosCutoff.w > -0.99f)
        {
            const float cTheta = dot(-Lp, normalize(ltSec.spotDirAndCosCutoff.xyz));
            if (cTheta <= ltSec.spotDirAndCosCutoff.w) { continue; }
            sAtten = smoothstep(ltSec.spotDirAndCosCutoff.w, min(1.0f, ltSec.spotDirAndCosCutoff.w + max(0.02f, (1.0f - ltSec.spotDirAndCosCutoff.w) * 0.25f)), cTheta);
        }
        const float3 cRad = max(colFall.rgb, 0.0f) * (pNdotL * dAtten * sAtten);
        const float pHat = dot(cRad, float3(0.2126f, 0.7152f, 0.0722f));
        if (pHat <= 1e-6f) { continue; }
        const float w = pHat * invSourceScale;
        wSum += w;
        const float u = float(rOut & 0x00FFFFFFu) * (1.0f / 16777216.0f);
        if (u * wSum < w)
        {
            winPdf = pHat;
            winRad = cRad;
            winDir = Lp;
            winDist = distSq * invD;
            winClear = restirComputeEmitterClearance(ltSec, Lp, winDist);
        }
    }
    if (winPdf <= 1e-6f || wSum <= 1e-6f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float vis = traceDxrPunctualShadowVis(hitWorldPos + hitN * 0.02f, winDir, winDist, winClear, 4u, float2(0.5f, 0.5f), 0.0f, true);
    if (vis <= 0.01f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float risW = min(wSum / max(winPdf, 1e-6f), 512.0f);
    float3 risRad = winRad * (vis * risW);
    const float risLuma = dot(risRad, float3(0.2126f, 0.7152f, 0.0722f));
    if (risLuma > 12.0f)
    {
        risRad *= (12.0f / risLuma);
    }
    return risRad;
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
                return float4(max(val.rgb, 0.0f), saturate(val.a * 0.25f));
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
    out float3x4 outO2W)
{
    outInstId = 0u;
    outPrimIdx = 0u;
    outRayT = ray.TMax;
    outBary = float2(0.0f, 0.0f);
    outO2W = (float3x4)0;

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
    bool radCacheActive)
{
    RayDesc blendRay = baseRay;
    blendRay.TMax = max(maxOverlayT, blendRay.TMin + 0.002f);

    float bT[4] = { 1e30f, 1e30f, 1e30f, 1e30f };
    uint bInst[4] = { 0u, 0u, 0u, 0u };
    uint bPrim[4] = { 0u, 0u, 0u, 0u };
    float2 bBary[4] = { float2(0.0f, 0.0f), float2(0.0f, 0.0f), float2(0.0f, 0.0f), float2(0.0f, 0.0f) };
    float3x4 bO2W[4] = { (float3x4)0, (float3x4)0, (float3x4)0, (float3x4)0 };
    uint bCount = 0u;

    FIREDODO_RAYQUERY rq;
    rq.TraceRayInline(gSceneTlas, RAY_FLAG_NONE, 0x01u, blendRay);
    uint totalGuard = 0u;
    uint visibleGuard = 0u;
    while (rq.Proceed() && totalGuard < 160u && visibleGuard < 48u)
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
        if (cT > maxOverlayT || (bCount == 4u && cT >= bT[3]))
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
        uint insPos = (bCount < 4u) ? bCount : 3u;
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
            if (uint(mk) > insPos)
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
        if (bCount < 4u)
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
    TextureCube<float4> irrProbeOv = ResourceDescriptorHeap[uSrvHeapFrameBase + 8205u];
    TextureCube<float4> reflProbeOv = ResourceDescriptorHeap[uSrvHeapFrameBase + 8198u];
    const float hitIrrScaleOv = (uDxrSoftShadowParams.w >= 0.0f) ? min(uDxrSoftShadowParams.w, 2.0f) : 0.5f;
    const float3 hitSunRadOv = max(uDxrIndirectParams.yzw, float3(0.0f, 0.0f, 0.0f));
    const float sunDayScaleOv = saturate(max(hitSunRadOv.r, max(hitSunRadOv.g, hitSunRadOv.b)));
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
        float4 oExtras = float4(0.0f, 0.0f, 0.0f, 0.0f);
        bool oUnlitFullbright = false;
        if (bInst[oi] < uInstanceCount)
        {
            oUnlitFullbright = ((gInstanceMeta[bInst[oi]].materialFlags & 1048576u) != 0u);
            if ((uDxrFlags.z & 1u) != 0u)
            {
                StructuredBuffer<float4> gInstExtrasOv = ResourceDescriptorHeap[uSrvHeapFrameBase + 8231u];
                oExtras = gInstExtrasOv[bInst[oi]];
            }
        }
        const float3 oEmissive = max(oExtras.xyz, float3(0.0f, 0.0f, 0.0f)) * oEmTex;
        float3 oShaded = float3(0.0f, 0.0f, 0.0f);
        if (oUnlitFullbright)
        {
            oShaded = max(oAlb.rgb, float3(0.0f, 0.0f, 0.0f)) + oEmissive;
        }
        else
        {
            const float3 oHitPos = baseRay.Origin + baseRay.Direction * bT[oi];
            const float3 oPunctual = evaluateDxrPunctualLightsAtHit(oHitPos, oN, 12u, pxCoord, uDxrFlags.w, 3u + uint(oi));
            const float3 oProbeIrr = max(irrProbeOv.SampleLevel(sClampOv, oN, 0.0f).rgb * hitIrrScaleOv, float3(0.0f, 0.0f, 0.0f));
            const float3 oProbeBounce = max(reflProbeOv.SampleLevel(sClampOv, oN, 4.0f).rgb, float3(0.0f, 0.0f, 0.0f));
            const float oSky = ((oN.z * 0.5f + 0.5f) * 0.22f + 0.08f) * sunDayScaleOv;
            float3 oAmbient = max(oSky.xxx, max(oProbeIrr, oProbeBounce * 0.65f) * 0.85f + oSky.xxx * 0.35f);
            if (radCacheActive)
            {
                const float4 oCache = dxrRadCacheLookup(oHitPos, oN, uDxrCameraOriginAndRoughCut.xyz);
                if (oCache.a > 0.01f)
                {
                    const float3 oIndirect = max(oCache.rgb - oPunctual, float3(0.0f, 0.0f, 0.0f)) * oCache.a;
                    oAmbient = max(oAmbient, oAmbient * 0.50f + oIndirect * 0.85f);
                }
            }
            const float3 oSunRgb = hitSunRadOv * (max(dot(oN, sunDir), 0.0f) * 0.50f);
            const float oMetal = saturate(oExtras.w * oOrmMetal);
            const float3 oDiffuse = max(oAlb.rgb, float3(0.0f, 0.0f, 0.0f)) * (1.0f - oMetal * 0.85f);
            oShaded = oDiffuse * (oSunRgb + oAmbient + oPunctual) + oEmissive;
        }
        outRgb = lerp(outRgb, oShaded, saturate(oAlb.a));
    }
    return outRgb;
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
    const bool writeRrGuides = ((uDxrFlags.x & 16u) != 0u);
    const bool traceSunShadows = ((uDxrFlags.x & 32u) != 0u);
    const bool traceReflections = ((uDxrFlags.x & 64u) != 0u);
    const bool writeRrHitDist = writeRrGuides && ((uDxrRadCacheParams.z & 1u) != 0u);
    const bool radCacheActive = ((uDxrRadCacheParams.z & 2u) != 0u) && (uDxrRadCacheParams.x > 0u);
    const bool multiBounceActive = (uDxrMultiBounceParams.x > 0.5f) && ((uDxrRadCacheParams.z & 4u) != 0u);
    const bool splitDiffGiActive = ((uDxrRadCacheParams.z & 8u) != 0u);
    const bool rrBypassDiffModulate = splitDiffGiActive && ((uDxrRadCacheParams.z & 16u) != 0u);
    const bool ptReplaceIndirect = ((uDxrRadCacheParams.z & 32u) != 0u);
    const bool replaceSpecIndirect = ptReplaceIndirect || ((uDxrRadCacheParams.z & 64u) != 0u);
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
        if (splitDiffGiActive)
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

    // 1. Sun Shadow Ray (DXR 1.1 Inline RayQuery: hardware RT cores on FORCE_OPAQUE instances, alpha-cutout callback on FORCE_NON_OPAQUE)
    float3 sunDir = uDxrSunDirAndMaxDist.xyz;
    const float sunLenSq = dot(sunDir, sunDir);
    sunDir = (sunLenSq > 1e-8f) ? (sunDir * rsqrt(sunLenSq)) : float3(0.0f, 0.0f, 1.0f);
    const float maxShadowDist = (uDxrSunDirAndMaxDist.w > 0.1f) ? uDxrSunDirAndMaxDist.w : 256.0f;

    float shadowVis = 1.0f;
    float shadowHitT = 0.0f;
    bool shadowHitRigged = false;
    if (traceSunShadows)
    {
        const float nDotL = dot(worldN, sunDir);
        if (nDotL <= 0.0f)
        {
            shadowVis = 0.0f;
        }
        else
        {
            // R108: Smooth grazing-angle shadow-terminator bias so curved skinned meshes and normal-mapped
            // surfaces never self-intersect flat BLAS triangles or strobe under Halton sub-pixel jitter.
            const float grazingSun = 1.0f - saturate(nDotL);
            const float shNormBias = max(normalBias, 0.024f) * (1.0f + 0.85f * grazingSun * grazingSun);
            const float3 shadowOrigin = hitWorldPos +
                worldN * shNormBias +
                sunDir * (0.010f * grazingSun);
            // Keep sun shadow rays deterministic along sunDir so 1-spp Owen-Sobol cone jitter does not strobe
            // dense alpha-cutout foliage (e.g. cherry blossom canopies). Soft contact-hardening penumbra is
            // already applied deterministically in CSScreenSpaceSunShadowMaskMain via blockerHitT.
            const float3 shadowRayDir = sunDir;
            RayDesc shadowRay;
            shadowRay.Origin = shadowOrigin;
            shadowRay.Direction = shadowRayDir;
            shadowRay.TMin = 0.015f;
            shadowRay.TMax = maxShadowDist;

            float shadowTrans = 1.0f;
            float minAlphaHitT = 1e9f;
            FIREDODO_RAYQUERY rqShadow;
            rqShadow.TraceRayInline(
                gSceneTlas,
                RAY_FLAG_NONE,
                0x02u,
                shadowRay);

            uint shadowSteps = 0u;
            uint emptyAlphaSkips = 0u;
            const uint shadowMaxSteps = max(maxShadowReflSteps, 96u);
            while (rqShadow.Proceed() && shadowSteps < shadowMaxSteps)
            {
                if (rqShadow.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE)
                {
                    const float candT = max(rqShadow.CandidateTriangleRayT(), 0.25f);
                    // Wildfire R159c: Keep DXR alpha-cutout shadow transmittance strictly commutative
                    // (order-independent across arbitrary hardware BVH visit order) by computing shMipLod
                    // solely from each candidate's own candT and giving overlapping foliage generous budgets.
                    const float shMipLod = clamp(log2(max(candT * 0.14f, 1.0f)), 0.25f, 1.25f);
                    const float cov = evaluateDxrCandidateAlphaCoverage(
                        rqShadow.CandidateInstanceID(),
                        rqShadow.CandidatePrimitiveIndex(),
                        rqShadow.CandidateTriangleBarycentrics(),
                        shMipLod);
                    if (cov <= 0.01f && emptyAlphaSkips < 160u)
                    {
                        ++emptyAlphaSkips;
                        continue;
                    }
                    ++shadowSteps;
                    if (cov > 0.15f)
                    {
                        if (candT < minAlphaHitT)
                        {
                            minAlphaHitT = candT;
                            const uint candInstId = rqShadow.CandidateInstanceID();
                            shadowHitRigged = (candInstId < uInstanceCount) && (gInstanceMeta[candInstId].vbArenaKind == 2u);
                        }
                    }
                    if (cov >= 0.98f)
                    {
                        shadowTrans = 0.0f;
                        rqShadow.CommitNonOpaqueTriangleHit();
                        rqShadow.Abort();
                        break;
                    }
                    shadowTrans *= (1.0f - cov);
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
                shadowHitT = max(rqShadow.CommittedRayT(), 0.01f);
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
    }
    float reflHitDist = 0.0f;
    bool reflHitDistValid = false;
    bool tracedReflRay = false;
)") + std::string(R"(
    // 2. Primary Surface Material Lookup + Glossy Reflection Ray
    const float roughCut = (uDxrCameraOriginAndRoughCut.w > 0.01f) ? uDxrCameraOriginAndRoughCut.w : 0.35f;
    const float mirrorMetallic = saturate(thin.a);
    const bool isSmoothMirrorPx = (roughness <= 0.08f);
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

    // Wildfire R153 (PT Steg 1A): Read rasterized Primary Albedo + Material Flags G-buffer (SRV 8238u)
    // to skip the wasted primary TLAS lookup ray (rqPrimShared) on ~98-99% of pixels and eliminate the
    // 0.18 grey fallback on surfaces omitted from TLAS (terrain, impostors, >4096 static parts).
    const bool hasPrimaryAlbedoGBuf = ((uDxrFlags.z & 2u) != 0u);
    if (hasPrimaryAlbedoGBuf)
    {
        Texture2D<float4> tPrimaryAlbedo = ResourceDescriptorHeap[uSrvHeapFrameBase + 8238u];
        const float4 primGbuf = tPrimaryAlbedo.Load(int3(dtid.xy, 0));
        const uint pFlags8 = uint(primGbuf.a * 255.0f + 0.5f);
        if ((pFlags8 & 1u) != 0u)
        {
            sharedPrimHit = true;
            sharedPrimRawAlbedo = dxrSrgbToLinearRgb(primGbuf.rgb);
            primIsPbr = (pFlags8 & 2u) != 0u;
            primIsRiggedSurface = (pFlags8 & 4u) != 0u;
            primIsRiggedCutout = (pFlags8 & 8u) != 0u;
            primIsExplicitMirror = (pFlags8 & 16u) != 0u;
            primHasEmissiveGbuf = (pFlags8 & 32u) != 0u;
            const float gbufMetal = float((pFlags8 >> 6u) & 3u) * (1.0f / 3.0f);
            gbufAuthoredMetal = primIsPbr ? gbufMetal : 0.0f;
            sharedPrimMetallic = isMirrorHintPx ? effMirrorMetallic : (primIsPbr ? gbufMetal : 0.0f);
        }
    }

    const bool needPrimLookupRay =
        !isMirrorHintPx &&
        ((!sharedPrimHit && (writeRrGuides || uDxrIndirectParams.x > 0.0f || (traceReflections && mirrorMetallic >= 0.20f && roughness < effRoughCut))) ||
         (sharedPrimHit && writeRrGuides && primHasEmissiveGbuf));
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
                StructuredBuffer<float4> gInstanceHdrExtras = ResourceDescriptorHeap[uSrvHeapFrameBase + 8231u];
                const float4 primExtras = gInstanceHdrExtras[primInstId];
                sharedPrimEmissive = max(primExtras.xyz, float3(0.0f, 0.0f, 0.0f)) * primEmTexRgb;
                if (!sharedPrimHit)
                {
                    uint primFlags = gInstanceMeta[primInstId].materialFlags;
                    primIsPbr = (primFlags & 32u) != 0u;
                    const bool primAlphaGlass = (gInstanceMeta[primInstId].baseColor.a < 0.98f) && ((primFlags & 2u) != 0u);
                    const bool primHasOrm = gInstanceMeta[primInstId].ormHeapIdx != 0u;
                    primIsRiggedSurface = (gInstanceMeta[primInstId].vbArenaKind == 2u) || ((primFlags & 128u) != 0u);
                    primIsRiggedCutout = (gInstanceMeta[primInstId].vbArenaKind == 2u) &&
                        ((gInstanceMeta[primInstId].uvScaleAndCutoff.z > 0.0f) || ((primFlags & (16u | 16384u)) != 0u));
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
                    primFlags = gInstanceMeta[primInstId].materialFlags;
                    primIsPbr = (primFlags & 32u) != 0u;
                    primAlphaGlass = (gInstanceMeta[primInstId].baseColor.a < 0.98f) && ((primFlags & 2u) != 0u);
                    primHasOrm = gInstanceMeta[primInstId].ormHeapIdx != 0u;
                    primIsRiggedSurface = (gInstanceMeta[primInstId].vbArenaKind == 2u) || ((primFlags & 128u) != 0u);
                    primIsRiggedCutout = (gInstanceMeta[primInstId].vbArenaKind == 2u) &&
                        ((gInstanceMeta[primInstId].uvScaleAndCutoff.z > 0.0f) || ((primFlags & (16u | 16384u)) != 0u));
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

    float4 reflColor = (traceReflections && isSmoothMirrorPx)
        ? float4(0.0f, 0.0f, 0.0f, -1e-4f)
        : float4(0.0f, 0.0f, 0.0f, 0.0f);
    if (traceReflections && roughness < effRoughCut && !(primIsRiggedCutout && roughness > 0.12f))
    {
        tracedReflRay = true;
        // R82 (DXR 6.4): Keep smooth/explicit mirrors razor sharp; importance-sample GGX lobe on glossy rough surfaces.
        const float3 reflDir = (isSmoothMirrorPx || actAsPlanarMirrorPx)
            ? normalize(reflect(incidentDir, worldN))
            : sampleDxrGgxReflectionDir(worldN, incidentDir, roughness, dtid.xy, uDxrFlags.w);
        RayDesc reflRay;
        reflRay.Origin = rayOrigin;
        reflRay.Direction = reflDir;
        reflRay.TMin = 0.015f;
        reflRay.TMax = maxShadowDist;

        uint reflHitInstId = 0u;
        uint reflHitPrimIdx = 0u;
        float reflHitRayT = maxShadowDist;
        float2 reflHitBary = float2(0.0f, 0.0f);
        float3x4 reflHitO2W = (float3x4)0;
        // Use deterministic mirror opaque+overlay compositing for ALL explicit mirrors AND smooth
        // metallic/chrome surfaces (roughness <= 0.08), because ReBLUR bypasses denoising on rough <= 0.08
        // so 1-spp stochastic alpha-blend otherwise flickers or turns transparent in pure PBR mirrors.
        const bool detMirrorReflAlpha = actAsPlanarMirrorPx || isSmoothMirrorPx;
        const float reflStochU = detMirrorReflAlpha ? -1.0f : dxrSampleOwenSobol2D(dtid.xy, uDxrFlags.w, 6u).x;
        const bool reflGeomHit = detMirrorReflAlpha
            ? dxrTraceMirrorOpaqueHit(
                reflRay,
                0x01u,
                maxShadowReflSteps,
                reflHitInstId,
                reflHitPrimIdx,
                reflHitRayT,
                reflHitBary,
                reflHitO2W)
            : dxrTraceShadedHit(
                reflRay,
                RAY_FLAG_NONE,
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
        const float3 nonMirrorSpecRgb = saturate(glossWeight * nonMirrorFresnelRgb);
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
        if (reflHitWaterPlane)
        {
            reflHitDist = reflWaterHitT;
            reflHitDistValid = true;
            const float3 waterN = float3(0.0f, 0.0f, 1.0f);
            const float3 waterReflDir = reflect(reflDir, waterN);
            TextureCube<float4> reflProbeW = ResourceDescriptorHeap[uSrvHeapFrameBase + 8198u];
            float3 waterSkyCol = max(reflProbeW.SampleLevel(sClampUnbiased, waterReflDir, 0.5f).rgb, float3(0.0f, 0.0f, 0.0f));
            const float3 hitSunRadW = max(uDxrIndirectParams.yzw, float3(0.0f, 0.0f, 0.0f));
            float waterSunVis = 1.0f;
            // Fas 3 S4: 1-bounce RT reflection on analytic water plane hits seen in mirrors/glass/glossy decks.
            if (actAsPlanarMirrorPx || roughness < 0.22f)
            {
                const float wMaxDist = min(maxShadowDist, 128.0f);
                RayDesc wReflRay;
                wReflRay.Origin = rayOrigin + reflDir * reflWaterHitT + float3(0.0f, 0.0f, 0.03f);
                wReflRay.Direction = waterReflDir;
                wReflRay.TMin = 0.02f;
                wReflRay.TMax = wMaxDist;

                uint wHitInstId = 0u;
                uint wHitPrimIdx = 0u;
                float wHitRayT = wMaxDist;
                float2 wHitBary = float2(0.0f, 0.0f);
                float3x4 wHitO2W = (float3x4)0;
                const float wStochU = detMirrorReflAlpha ? -1.0f : dxrSampleOwenSobol2D(dtid.xy, uDxrFlags.w, 10u).x;
                if (dxrTraceShadedHit(
                        wReflRay,
                        RAY_FLAG_NONE,
                        0x01u,
                        maxSecondarySteps,
                        wStochU,
                        wHitInstId,
                        wHitPrimIdx,
                        wHitRayT,
                        wHitBary,
                        wHitO2W))
                {
                    float3 wHitN = float3(0.0f, 0.0f, 1.0f);
                    float wHitRough = 0.5f;
                    float wHitOrmMetal = 1.0f;
                    float3 wHitEmTexRgb = float3(1.0f, 1.0f, 1.0f);
                    const float wTotT = reflWaterHitT + wHitRayT;
                    const float wPrimFoot = (2.0f / max(float(vpH), 360.0f)) * max(viewDist, 0.25f);
                    const float wConeW = wPrimFoot + wTotT * (0.015f + roughness * roughness * 0.85f);
                    const float wMipLod = clamp(log2(max(1.0f, wConeW * 20.0f)), 0.0f, 5.0f);
                    const float4 wHitAlb = sampleDxrHitAlbedoAndNormal(
                        wHitInstId,
                        wHitPrimIdx,
                        wHitBary,
                        wHitO2W,
                        wMipLod,
                        wHitN,
                        wHitRough,
                        wHitOrmMetal,
                        wHitEmTexRgb);
                    if (dot(wHitN, waterReflDir) > 0.0f)
                    {
                        wHitN = -wHitN;
                    }
                    float4 wHitExtras = float4(0.0f, 0.0f, 0.0f, 0.0f);
                    if ((uDxrFlags.z & 1u) != 0u && wHitInstId < uInstanceCount)
                    {
                        StructuredBuffer<float4> gInstanceHdrExtrasW = ResourceDescriptorHeap[uSrvHeapFrameBase + 8231u];
                        wHitExtras = gInstanceHdrExtrasW[wHitInstId];
                    }
                    TextureCube<float4> irrProbeW = ResourceDescriptorHeap[uSrvHeapFrameBase + 8205u];
                    const float wIrrScale = (uDxrSoftShadowParams.w >= 0.0f) ? min(uDxrSoftShadowParams.w, 2.0f) : 0.5f;
                    const float3 wProbeIrr = max(irrProbeW.SampleLevel(sClampUnbiased, wHitN, 0.0f).rgb * wIrrScale, float3(0.0f, 0.0f, 0.0f));
                    const float3 wProbeBounce = max(reflProbeW.SampleLevel(sClampUnbiased, wHitN, 4.0f).rgb, float3(0.0f, 0.0f, 0.0f));
                    const float wDayScale = saturate(max(hitSunRadW.r, max(hitSunRadW.g, hitSunRadW.b)));
                    const float wSkyFill = (wHitN.z * 0.5f + 0.5f) * 0.22f * wDayScale;
                    const float3 wAmbient = max(wSkyFill.xxx, max(wProbeIrr, wProbeBounce * 0.65f) * 0.65f);
                    const float3 wSunRgb = hitSunRadW * (max(dot(wHitN, sunDir), 0.0f) * 0.75f);
                    const float wMetal = saturate(wHitExtras.w * wHitOrmMetal);
                    const float3 wEmissive = max(wHitExtras.xyz, float3(0.0f, 0.0f, 0.0f)) * wHitEmTexRgb;
                    const float3 wDiffuse = max(wHitAlb.rgb, float3(0.0f, 0.0f, 0.0f)) * (1.0f - wMetal * 0.85f);
                    float3 wShaded = wDiffuse * (wSunRgb + wAmbient) + wEmissive;
                    const float wRegCap = actAsPlanarMirrorPx ? 16.0f : lerp(12.0f, 3.5f, smoothstep(0.12f, 0.55f, roughness));
                    const float wLuma = dot(wShaded, float3(0.2126f, 0.7152f, 0.0722f));
                    if (wLuma > wRegCap)
                    {
                        wShaded *= (wRegCap / wLuma);
                    }
                    const float wDistFade = 1.0f - smoothstep(wMaxDist * 0.75f, wMaxDist, wHitRayT);
                    waterSkyCol = lerp(waterSkyCol, wShaded, wDistFade);
                    waterSunVis = 1.0f - wDistFade;
                }
            }
            const float sunGlint = pow(saturate(dot(waterReflDir, sunDir)), 48.0f) * max(sunDir.z, 0.0f) * waterSunVis;
            const float wCos = saturate(-reflDir.z);
            const float wFresnel = 0.02f + 0.98f * pow(1.0f - wCos, 5.0f);
            const float3 waterDeep = max(uDxrWaterFogColor.rgb, float3(0.005f, 0.02f, 0.035f)) *
                (0.30f + 0.70f * saturate(max(hitSunRadW.r, max(hitSunRadW.g, hitSunRadW.b))));
            const float3 shadedWater = lerp(waterDeep, waterSkyCol, saturate(wFresnel * 0.85f + 0.12f)) + hitSunRadW * (sunGlint * 0.85f);
            const float3 finalWaterRgb = detMirrorReflAlpha
                ? dxrCompositeMirrorAlphaOverlays(reflRay, reflWaterHitT + 0.001f, shadedWater, sunDir, vpH, viewDist, dtid.xy, radCacheActive)
                : shadedWater;
            const float mirrorSmoothW = 1.0f - smoothstep(0.06f, 0.12f, roughness);
            if (actAsPlanarMirrorPx)
            {
                const float baseMirW = max(saturate(glossWeight * mirrorScalarFresnel), 0.98f * mirrorSmoothW);
                const float reflWeight = isMetallicTexturedMirrorPx ? saturate(baseMirW * mirTexturedTintPeak) : baseMirW;
                const float3 reflTint = isMetallicTexturedMirrorPx ? (baseMirW * mirTexturedTintRgb) : reflWeight.xxx;
                const float encodedAlpha = (isSmoothMirrorPx && reflWeight < 0.05f) ? -max(reflWeight, 1e-4f) : reflWeight;
                reflColor = float4(finalWaterRgb * reflTint, encodedAlpha);
            }
            else
            {
                const float reflWeight = nonMirrorAlpha;
                const float encodedAlpha = (isSmoothMirrorPx && reflWeight < 0.05f) ? -max(reflWeight, 1e-4f) : reflWeight;
                reflColor = float4(finalWaterRgb * nonMirrorSpecRgb, encodedAlpha);
            }
        }
        else if (reflGeomHit)
        {
            float3 hitN = float3(0.0f, 0.0f, 1.0f);
            float hitRough = 0.5f;
            float hitOrmMetalScale = 1.0f;
            float3 hitEmTexRgb = float3(1.0f, 1.0f, 1.0f);
            const uint hitInstId = reflHitInstId;
            const float hitT = reflHitRayT;
            reflHitDist = max(hitT, 0.0f);
            reflHitDistValid = true;
            const float3 reflHitPos = rayOrigin + reflDir * hitT;
            // R82 + Fas 3 S6: Analytic ray-cone footprint mip selection (primary spread + roughness cone).
            const float primaryFootprint = (2.0f / max(float(vpH), 360.0f)) * max(viewDist, 0.25f);
            const float reflConeW = primaryFootprint + hitT * (0.012f + roughness * roughness * 0.85f);
            const float reflMipLod = clamp(log2(max(1.0f, reflConeW * 20.0f)), 0.0f, 5.0f);
            const float4 hitAlbedo = sampleDxrHitAlbedoAndNormal(
                hitInstId,
                reflHitPrimIdx,
                reflHitBary,
                reflHitO2W,
                reflMipLod,
                hitN,
                hitRough,
                hitOrmMetalScale,
                hitEmTexRgb);
            if (dot(hitN, reflDir) > 0.0f)
            {
                hitN = -hitN;
            }
)") + std::string(R"(
            float4 hitExtras = float4(0.0f, 0.0f, 0.0f, 0.0f);
            if ((uDxrFlags.z & 1u) != 0u && hitInstId < uInstanceCount)
            {
                StructuredBuffer<float4> gInstanceHdrExtras = ResourceDescriptorHeap[uSrvHeapFrameBase + 8231u];
                hitExtras = gInstanceHdrExtras[hitInstId];
            }
            const float hitNdotL = max(dot(hitN, sunDir), 0.0f);
            float hitSunVis = 0.0f;
            if (hitNdotL > 0.0f)
            {
                hitSunVis = 1.0f;
                RayDesc reflShadowRay;
                reflShadowRay.Origin = reflHitPos + hitN * max(0.015f, 0.003f * hitT);
                reflShadowRay.Direction = sunDir;
                reflShadowRay.TMin = 0.010f;
                reflShadowRay.TMax = maxShadowDist;

                FIREDODO_RAYQUERY rqReflShadow;
                rqReflShadow.TraceRayInline(
                    gSceneTlas,
                    RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | FIREDODO_RAY_FLAG_SEC_OMM,
                    0x02u,
                    reflShadowRay);
                uint rsSteps = 0u;
                // Paket 5: Use deterministic 0.50 alpha cutoff on crisp mirror secondary sun shadows
                // (mirrors bypass ReBLUR, so 1-spp stochastic leaf noise otherwise flickers directly in mirrors).
                const bool detMirrorAlpha = actAsPlanarMirrorPx && isSmoothMirrorPx;
                const float rsStochU = detMirrorAlpha ? 0.5f : dxrSampleOwenSobol2D(dtid.xy, uDxrFlags.w, 9u).x;
                while (rqReflShadow.Proceed() && rsSteps < maxSecondarySteps)
                {
                    ++rsSteps;
                    if (rqReflShadow.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE)
                    {
                        const float alphaThresh = detMirrorAlpha ? 0.5f : frac(rsStochU + float(rsSteps) * 0.61803399f);
                        if (evaluateDxrCandidateAlphaPassed(
                                rqReflShadow.CandidateInstanceID(),
                                rqReflShadow.CandidatePrimitiveIndex(),
                                rqReflShadow.CandidateTriangleBarycentrics(),
                                rqReflShadow.CandidateObjectToWorld3x4(),
                                alphaThresh))
                        {
                            rqReflShadow.CommitNonOpaqueTriangleHit();
                        }
                    }
                }
                if (rqReflShadow.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
                {
                    hitSunVis = 0.0f;
                }
            }
            const float3 hitPunctual = evaluateDxrPunctualLightsAtHit(reflHitPos, hitN, 24u, dtid.xy, uDxrFlags.w, 2u);
            TextureCube<float4> irrProbe = ResourceDescriptorHeap[uSrvHeapFrameBase + 8205u];
            TextureCube<float4> reflProbeHit = ResourceDescriptorHeap[uSrvHeapFrameBase + 8198u];
            const float hitIrrScale = (uDxrSoftShadowParams.w >= 0.0f) ? min(uDxrSoftShadowParams.w, 2.0f) : 0.5f;
            const float3 hitProbeIrr = max(irrProbe.SampleLevel(sClampUnbiased, hitN, 0.0f).rgb * hitIrrScale, float3(0.0f, 0.0f, 0.0f));
            const float3 hitProbeBounce = max(reflProbeHit.SampleLevel(sClampUnbiased, hitN, 4.0f).rgb, float3(0.0f, 0.0f, 0.0f));
            const float3 hitProbeAmbient = max(hitProbeIrr, hitProbeBounce * 0.65f);
            // R78 (D5): Shade DXR reflection hits with live EEP sun radiance instead of fixed white,
            // and scale fallback sky fill by sun brightness so night reflections rely on probes/lights.
            const float3 hitSunRad = max(uDxrIndirectParams.yzw, float3(0.0f, 0.0f, 0.0f));
            const float3 hitSunRgb = hitSunRad * (hitNdotL * hitSunVis * 0.75f);
            const float sunDayScale = saturate(max(hitSunRad.r, max(hitSunRad.g, hitSunRad.b)));
            const float hitSky = ((hitN.z * 0.5f + 0.5f) * 0.22f + (((actAsPlanarMirrorPx || mirrorMetallic > 0.5f) && hitSunVis < 0.01f) ? 0.14f : 0.0f)) * sunDayScale;
            float3 hitAmbient = (hitSunVis < 0.01f)
                ? max(hitSky.xxx, hitProbeAmbient * 0.85f + hitSky.xxx * 0.55f)
                : (hitSky.xxx + hitProbeAmbient * 0.25f);
            if (radCacheActive)
            {
                const float4 rCache = dxrRadCacheLookup(reflHitPos, hitN, uDxrCameraOriginAndRoughCut.xyz);
                if (rCache.a > 0.01f)
                {
                    const float3 rIndirectFill = max(rCache.rgb - (hitSunRgb + hitPunctual), float3(0.0f, 0.0f, 0.0f)) * rCache.a;
                    hitAmbient = max(hitAmbient, hitAmbient * 0.50f + rIndirectFill * 0.85f);
                }
            }
            const float hitMetallic = saturate(hitExtras.w * hitOrmMetalScale);
            const float3 hitEmissive = max(hitExtras.xyz, float3(0.0f, 0.0f, 0.0f)) * hitEmTexRgb;
            const float3 hitDiffuse = max(hitAlbedo.rgb, float3(0.0f, 0.0f, 0.0f)) * (1.0f - hitMetallic * 0.85f);
            float3 shadedHit = hitDiffuse * (hitSunRgb + hitAmbient + hitPunctual) + hitEmissive;
            // Fas 3 S6: Roughness-gated path regularization tames 1-spp glossy reflection fireflies while keeping mirrors HDR sharp.
            if (!actAsPlanarMirrorPx && roughness > 0.12f)
            {
                const float regCap = lerp(12.0f, 3.5f, smoothstep(0.12f, 0.55f, roughness));
                const float shLuma = dot(shadedHit, float3(0.2126f, 0.7152f, 0.0722f));
                if (shLuma > regCap)
                {
                    shadedHit *= (regCap / shLuma);
                }
            }
            const float mirrorSmoothW = 1.0f - smoothstep(0.06f, 0.12f, roughness);
            const float3 finalHitRgb = detMirrorReflAlpha
                ? dxrCompositeMirrorAlphaOverlays(reflRay, hitT + 0.001f, shadedHit, sunDir, vpH, viewDist, dtid.xy, radCacheActive)
                : shadedHit;
            if (actAsPlanarMirrorPx)
            {
                const float baseMirW = max(saturate(glossWeight * mirrorScalarFresnel), 0.98f * mirrorSmoothW);
                const float reflWeight = isMetallicTexturedMirrorPx ? saturate(baseMirW * mirTexturedTintPeak) : baseMirW;
                const float3 reflTint = isMetallicTexturedMirrorPx ? (baseMirW * mirTexturedTintRgb) : reflWeight.xxx;
                const float encodedAlpha = (isSmoothMirrorPx && reflWeight < 0.05f) ? -max(reflWeight, 1e-4f) : reflWeight;
                reflColor = float4(finalHitRgb * reflTint, encodedAlpha);
            }
            else
            {
                const float reflWeight = nonMirrorAlpha;
                const float encodedAlpha = (isSmoothMirrorPx && reflWeight < 0.05f) ? -max(reflWeight, 1e-4f) : reflWeight;
                reflColor = float4(finalHitRgb * nonMirrorSpecRgb, encodedAlpha);
            }
        }
        else
        {
            TextureCube<float4> reflProbe = ResourceDescriptorHeap[uSrvHeapFrameBase + 8198u];
            const float3 envCol = max(reflProbe.SampleLevel(sClampUnbiased, reflDir, roughness * 5.0f).rgb, float3(0.0f, 0.0f, 0.0f));
            // Paket 5: On DXR ray miss for active mirrors, reflect clean sky/probe cubemap at full weight (0.92)
            // instead of 0.10 fall-through that leaked mismatched raster planar mirrors when turning the camera.
            const bool hasMissEnv = (dot(envCol, envCol) > 1e-5f);
            const float missScale = actAsPlanarMirrorPx
                ? 0.98f
                : (replaceSpecIndirect
                    ? (hasMissEnv ? 1.0f : 0.0f)
                    : (isSmoothMirrorPx ? (hasMissEnv ? 0.10f : 0.0f) : 0.25f));
            const float3 finalEnvRgb = detMirrorReflAlpha
                ? dxrCompositeMirrorAlphaOverlays(reflRay, maxShadowDist, envCol, sunDir, vpH, viewDist, dtid.xy, radCacheActive)
                : envCol;
            if (actAsPlanarMirrorPx)
            {
                const float baseEnvW = saturate(missScale * glossWeight * mirrorScalarFresnel);
                const float envWeight = isMetallicTexturedMirrorPx ? saturate(baseEnvW * mirTexturedTintPeak) : baseEnvW;
                const float3 envTint = isMetallicTexturedMirrorPx ? (baseEnvW * mirTexturedTintRgb) : envWeight.xxx;
                const float encodedAlpha = isSmoothMirrorPx
                    ? ((envWeight < 0.05f) ? -max(envWeight, 1e-4f) : envWeight)
                    : envWeight;
                reflColor = float4(finalEnvRgb * envTint, encodedAlpha);
            }
            else if (replaceSpecIndirect && !hasMissEnv && !detMirrorReflAlpha)
            {
                // Preserve raster specular IBL when no reflection probe cubemap is bound.
                reflColor = float4(0.0f, 0.0f, 0.0f, 0.0f);
            }
            else
            {
                const float effMissScale = (replaceSpecIndirect && !hasMissEnv && detMirrorReflAlpha)
                    ? ((dot(finalEnvRgb, finalEnvRgb) > 1e-6f) ? 1.0f : 0.0f)
                    : missScale;
                const float3 envSpecRgb = saturate(effMissScale * nonMirrorSpecRgb);
                const float envWeight = saturate(effMissScale * nonMirrorAlpha);
                const float encodedAlpha = isSmoothMirrorPx
                    ? ((envWeight < 0.05f) ? -max(envWeight, 1e-4f) : envWeight)
                    : envWeight;
                reflColor = float4(finalEnvRgb * envSpecRgb, encodedAlpha);
            }
        }
    }
)") + std::string(R"(
    if (writeRrGuides)
    {
        float3 rrDiffuse = max(sharedPrimRawAlbedo, float3(0.0f, 0.0f, 0.0f)) * (1.0f - sharedPrimMetallic);
        float3 rrF0 = lerp(float3(0.04f, 0.04f, 0.04f), max(sharedPrimRawAlbedo, float3(0.0f, 0.0f, 0.0f)), sharedPrimMetallic);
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
        const float4 c0 = float4(-1.0f, -0.0275f, -0.572f, 0.022f);
        const float4 c1 = float4(1.0f, 0.0425f, 1.04f, -0.04f);
        const float4 r = roughness * c0 + c1;
        const float a004 = min(r.x * r.x, exp2(-9.28f * ndotv)) * r.x + r.y;
        const float2 AB = float2(-1.04f, 1.04f) * a004 + r.zw;
        const float3 rrSpecular = max(rrF0 * AB.x + AB.y, float3(0.0f, 0.0f, 0.0f));

        RWTexture2D<float4> uRrDiff = ResourceDescriptorHeap[uSrvHeapFrameBase + 8235u];
        RWTexture2D<float4> uRrSpec = ResourceDescriptorHeap[uSrvHeapFrameBase + 8236u];
        RWTexture2D<float4> uRrNorm = ResourceDescriptorHeap[uSrvHeapFrameBase + 8237u];
        uRrDiff[dtid.xy] = float4(rrDiffuse, 1.0f);
        uRrSpec[dtid.xy] = float4(rrSpecular, 1.0f);
        uRrNorm[dtid.xy] = float4(worldN, roughness);
    }
)") + std::string(R"(
    // 3. 1-Bounce Indirect Diffuse Lighting (1-ray Owen-Sobol cosine-hemisphere + 6-step shadow)
    // Phase 2 (ReBLUR): When splitDiffGiActive is enabled, write PURE demodulated diffuse irradiance
    // into uDiffGiOut (slot 8221u) so glossy floors get BOTH denoised specular reflections AND
    // albedo-preserving demodulated diffuse GI simultaneously.
    float4 diffGiOut = float4(0.0f, 0.0f, 0.0f, 0.0f);
    const float diffGiReflCut = splitDiffGiActive ? 0.94f : 0.90f;
    if (uDxrIndirectParams.x > 0.0f && !actAsPlanarMirrorPx && sharedPrimHit && abs(reflColor.a) < diffGiReflCut)
    {
        if (splitDiffGiActive)
        {
            // Mark valid traced diffuse sample (0 irradiance on sky miss averages accurately with hits).
            diffGiOut = float4(0.0f, 0.0f, 0.0f, 1.0f);
        }
        const float3 baseRawAlb = sharedPrimRawAlbedo;
        const float3 primaryAlbedo = baseRawAlb * (1.0f - sharedPrimMetallic);

        const float3 upRef = (abs(worldN.z) < 0.999f) ? float3(0.0f, 0.0f, 1.0f) : float3(1.0f, 0.0f, 0.0f);
        const float3 tangent = normalize(cross(upRef, worldN));
        const float3 bitangent = cross(worldN, tangent);

        const float bounceMaxDist = min(maxShadowDist, 32.0f);
        const bool needSunShadowOnBounce = max(uDxrIndirectParams.y, max(uDxrIndirectParams.z, uDxrIndirectParams.w)) > 1e-4f;
)") + std::string(R"(
        // Wildfire R153 (PT Steg 1C): Spatiotemporal Owen-scrambled 2D Sobol cosine-hemisphere sampling.
        const float2 xiBounce = dxrSampleOwenSobol2D(dtid.xy, uDxrFlags.w, 1u);
        const float u1 = clamp(xiBounce.x, 0.001f, 0.999f);
        const float u2 = xiBounce.y;
        const float r = sqrt(u1);
        const float phi = 6.2831853f * u2;
        float sPhi = 0.0f;
        float cPhi = 1.0f;
        sincos(phi, sPhi, cPhi);
        const float zCos = sqrt(max(1.0f - u1, 0.0f));
        const float3 bounceDir = normalize(tangent * (r * cPhi) + bitangent * (r * sPhi) + worldN * zCos);

        const float3 bounceOrig = primIsRiggedSurface
            ? (hitWorldPos + worldN * max(normalBias, primIsRiggedCutout ? 0.06f : 0.045f))
            : rayOrigin;
        RayDesc bounceRay;
        bounceRay.Origin = bounceOrig;
        bounceRay.Direction = bounceDir;
        bounceRay.TMin = primIsRiggedSurface ? (primIsRiggedCutout ? 0.04f : 0.03f) : 0.015f;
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
            const float4 bAlbedo = sampleDxrHitAlbedoAndNormal(
                bInstId,
                bPrimIdx,
                bBary,
                bO2W,
                bounceMipLod,
                bHitN,
                bHitRough,
                bOrmMetalScale,
                bEmTexRgb);
            if (dot(bHitN, bounceDir) > 0.0f)
            {
                bHitN = -bHitN;
            }
            float4 bExtras = float4(0.0f, 0.0f, 0.0f, 0.0f);
            if ((uDxrFlags.z & 1u) != 0u && bInstId < uInstanceCount)
            {
                StructuredBuffer<float4> gInstanceHdrExtras = ResourceDescriptorHeap[uSrvHeapFrameBase + 8231u];
                bExtras = gInstanceHdrExtras[bInstId];
            }
            const float3 bDiffuse = max(bAlbedo.rgb, 0.0f) * (1.0f - saturate(bExtras.w * bOrmMetalScale) * 0.85f);
            // Option A (club blowout fix): Keep regular diffuse bounce unattenuated under ptReplaceIndirect,
            // but locally damp and cap emissive bounce so decorative SL glow / LED walls / dance floors
            // give colored nearby spill without flooding an entire interior with washed-out white light.
            const float3 bEmissive = min(max(bExtras.xyz, 0.0f) * bEmTexRgb, float3(0.55f, 0.55f, 0.55f));
            const float bEmDistAtten = ptReplaceIndirect ? rcp(1.0f + 0.12f * bHitT * bHitT) : 1.0f;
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
            if (multiBounceActive && bHasDiffuse)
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
                b2Ray.TMin = 0.020f;
                b2Ray.TMax = min(bounceMaxDist, 16.0f);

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
                    const float4 b2Albedo = sampleDxrHitAlbedoAndNormal(
                        b2InstId,
                        b2PrimIdx,
                        b2Bary,
                        b2O2W,
                        b2MipLod,
                        b2HitN,
                        b2HitRough,
                        b2OrmMetalScale,
                        b2EmTexRgb);
                    if (dot(b2HitN, b2Dir) > 0.0f)
                    {
                        b2HitN = -b2HitN;
                    }
                    float4 b2Extras = float4(0.0f, 0.0f, 0.0f, 0.0f);
                    if ((uDxrFlags.z & 1u) != 0u && b2InstId < uInstanceCount)
                    {
                        StructuredBuffer<float4> gInstanceHdrExtras2 = ResourceDescriptorHeap[uSrvHeapFrameBase + 8231u];
                        b2Extras = gInstanceHdrExtras2[b2InstId];
                    }
                    // Energy-conserving albedo cap <= 0.82 guarantees infinite-bounce cache recursion never diverges.
                    const float3 b2Diffuse = min(
                        max(b2Albedo.rgb, 0.0f) * (1.0f - saturate(b2Extras.w * b2OrmMetalScale) * 0.85f),
                        float3(0.82f, 0.82f, 0.82f));
                    const float3 b2Emissive = min(max(b2Extras.xyz, 0.0f) * b2EmTexRgb, float3(0.35f, 0.35f, 0.35f));
                    const float4 b2Cache = radCacheActive
                        ? dxrRadCacheLookup(b2HitPos, b2HitN, uDxrCameraOriginAndRoughCut.xyz)
                        : float4(0.0f, 0.0f, 0.0f, 0.0f);
                    float3 b2Irrad = b2Cache.rgb;
                    if (b2Cache.a < 0.99f)
                    {
                        // Phase 2 (F15): Bootstrap cold radiance cache from probe irradiance instead of
                        // unshadowed sun * 0.40 so dark interiors do not leak daylight after teleport.
                        const uint b2ColdSamplerBank = min(uSrvHeapFrameBase >> 15u, 2u) * 16u;
                        SamplerState sB2ColdClamp = SamplerDescriptorHeap[b2ColdSamplerBank + 8u];
                        TextureCube<float4> irrProbeB2Cold = ResourceDescriptorHeap[uSrvHeapFrameBase + 8205u];
                        const float b2ProbeScale = (uDxrSoftShadowParams.w > 0.001f) ? uDxrSoftShadowParams.w : 0.0f;
                        float3 b2Bootstrap = min(max(irrProbeB2Cold.SampleLevel(sB2ColdClamp, b2HitN, 0.0f).rgb * b2ProbeScale, float3(0.0f, 0.0f, 0.0f)), float3(1.5f, 1.5f, 1.5f));
                        if (b2Cache.a < 0.25f && uDxrRestirParams0.x > 0.5f)
                        {
                            b2Bootstrap += evaluateDxrPunctualLightsAtHit(b2HitPos, b2HitN, 8u, dtid.xy, uDxrFlags.w, 5u) * 0.75f;
                        }
                        b2Irrad = lerp(b2Bootstrap, b2Cache.rgb, saturate(b2Cache.a));
                    }
                    const float b2EmDistAtten = ptReplaceIndirect ? rcp(1.0f + 0.18f * b2HitT * b2HitT) : 1.0f;
                    const float b2DistAtten = ptReplaceIndirect ? 1.0f : (1.0f / (1.0f + 0.006f * b2HitT * b2HitT));
                    float3 b2Rad = (b2Diffuse * b2Irrad + b2Emissive * b2EmDistAtten) * b2DistAtten;
                    const float b2Luma = dot(b2Rad, float3(0.2126f, 0.7152f, 0.0722f));
                    if (b2Luma > 2.5f)
                    {
                        b2Rad *= (2.5f / b2Luma);
                    }
                    bIndirect2 = b2Rad;
                }
                else
                {
                    const uint b2SamplerBank = min(uSrvHeapFrameBase >> 15u, 2u) * 16u;
                    SamplerState sB2Clamp = SamplerDescriptorHeap[b2SamplerBank + 8u];
                    TextureCube<float4> irrProbeB2 = ResourceDescriptorHeap[uSrvHeapFrameBase + 8205u];
                    const float b2SkyScale = (uDxrSoftShadowParams.w > 0.001f) ? uDxrSoftShadowParams.w : 0.0f;
                    const float3 b2Sky = max(irrProbeB2.SampleLevel(sB2Clamp, b2Dir, 0.0f).rgb * b2SkyScale, float3(0.0f, 0.0f, 0.0f));
                    bIndirect2 = min(b2Sky * 0.85f, float3(1.8f, 1.8f, 1.8f));
                }
            }
            else if (ptReplaceIndirect && bHasDiffuse)
            {
                // I13: In Tier 2 (PT Direct, 1-bounce) where bounce-2 tracing is disabled, approximate
                // multi-bounce fill at the bounce-1 hit from the irradiance/reflection probe so dark
                // interiors without direct light do not collapse to the ambient floor.
                const uint b1SamplerBank = min(uSrvHeapFrameBase >> 15u, 2u) * 16u;
                SamplerState sB1Clamp = SamplerDescriptorHeap[b1SamplerBank + 8u];
                const float b1ProbeScale = uDxrSoftShadowParams.w;
                if (b1ProbeScale > 0.001f)
                {
                    TextureCube<float4> irrProbeB1 = ResourceDescriptorHeap[uSrvHeapFrameBase + 8205u];
                    bIndirect2 = min(max(irrProbeB1.SampleLevel(sB1Clamp, bHitN, 0.0f).rgb * b1ProbeScale, float3(0.0f, 0.0f, 0.0f)), float3(1.5f, 1.5f, 1.5f));
                }
                else
                {
                    TextureCube<float4> reflProbeB1 = ResourceDescriptorHeap[uSrvHeapFrameBase + 8198u];
                    const float3 reflAmbB1 = max(reflProbeB1.SampleLevel(sB1Clamp, bHitN, 4.0f).rgb * 0.65f, float3(0.0f, 0.0f, 0.0f));
                    bIndirect2 = min(reflAmbB1, float3(1.5f, 1.5f, 1.5f));
                }
            }
            const float mbScale = clamp(uDxrMultiBounceParams.w, 0.0f, 1.5f);
            const float3 bTotalIrrad = bDirectIrrad + bIndirect2 * mbScale;
            if (radCacheActive)
            {
                const bool lowResViewport = (vpW * vpH) <= 65536u;
                if (lowResViewport || (((dtid.x ^ dtid.y ^ uDxrRadCacheParams.w) & 3u) == 0u))
                {
                    dxrRadCacheAccumulate(bHitPos, bHitN, uDxrCameraOriginAndRoughCut.xyz, bTotalIrrad);
                }
            }
            const float3 bounceRad = (bDiffuse * bTotalIrrad + bEmissive * bEmDistAtten) * distAtten;
            const float bounceLuma = dot(bounceRad, float3(0.2126f, 0.7152f, 0.0722f));
            const float3 clampedBounceRad = (bounceLuma > 3.5f) ? (bounceRad * (3.5f / bounceLuma)) : bounceRad;
            if (splitDiffGiActive)
            {
                diffGiOut = float4(rrBypassDiffModulate ? (primaryAlbedo * clampedBounceRad) : clampedBounceRad, 1.0f);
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
                    if (splitDiffGiActive)
                    {
                        const float3 waterBounceRgb = min(waterRad, float3(1.5f, 1.5f, 1.5f));
                        diffGiOut = float4(rrBypassDiffModulate ? (primaryAlbedo * waterBounceRgb) : waterBounceRgb, 1.0f);
                    }
                    else
                    {
                        reflColor.rgb += primaryAlbedo * min(waterRad, float3(1.5f, 1.5f, 1.5f)) * (1.0f - saturate(abs(reflColor.a)));
                    }
                }
            }
)") + std::string(R"(
            // I4: Downward misses above water whose analytic plane hit exceeds bounceMaxDist
            // (e.g. skyboxes and elevated platforms) must fall through to the probe/sky miss branch.
            if (!hitAnalyticWater && ptReplaceIndirect && splitDiffGiActive)
            {
                // Phase 2 (F1) + I14: Bounce-1 sky miss fetches probe irradiance scaled by probeAmbScale
                // when a valid irradiance probe is bound; when no probe is bound (e.g. classic sky / teleport),
                // fall back to EEP ambient color instead of marking a=0 so denoiser temporal history never resets.
                const float bmProbeScale = uDxrSoftShadowParams.w;
                const uint bmSamplerBank = min(uSrvHeapFrameBase >> 15u, 2u) * 16u;
                SamplerState sBmClamp = SamplerDescriptorHeap[bmSamplerBank + 8u];
                if (bmProbeScale > 0.001f)
                {
                    TextureCube<float4> irrProbeBm = ResourceDescriptorHeap[uSrvHeapFrameBase + 8205u];
                    const float3 skyMissRad = min(max(irrProbeBm.SampleLevel(sBmClamp, bounceDir, 0.0f).rgb * bmProbeScale, float3(0.0f, 0.0f, 0.0f)), float3(2.5f, 2.5f, 2.5f));
                    diffGiOut = float4(rrBypassDiffModulate ? (primaryAlbedo * skyMissRad) : skyMissRad, 1.0f);
                }
                else
                {
                    // I14: Fallback to reflection probe low mip (or live sun fill) with a=1.0 so alternating
                    // hit/miss pixels never wipe temporal denoiser history under classic sky or login warmup.
                    TextureCube<float4> reflProbeBm = ResourceDescriptorHeap[uSrvHeapFrameBase + 8198u];
                    const float3 reflSkyMiss = max(reflProbeBm.SampleLevel(sBmClamp, bounceDir, 4.0f).rgb * 0.65f, float3(0.0f, 0.0f, 0.0f));
                    const float3 fallbackSkyRad = (dot(reflSkyMiss, reflSkyMiss) > 1e-6f)
                        ? min(reflSkyMiss, float3(2.0f, 2.0f, 2.0f))
                        : min(max(uDxrIndirectParams.yzw * 0.18f, float3(0.0f, 0.0f, 0.0f)), float3(0.80f, 0.80f, 0.80f));
                    diffGiOut = float4(rrBypassDiffModulate ? (primaryAlbedo * fallbackSkyRad) : fallbackSkyRad, 1.0f);
                }
            }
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
    if (splitDiffGiActive)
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
    if (unnormNdotL <= 0.0f && projAmbiance <= 1e-4f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }

    const float normD2 = saturate(distSq * rcp(max(radSq, 1e-8f)));
    const float edgeWin = 1.0f - normD2;
    const float falloffExp = clamp(lt.colorLinearAndFalloff.w, 0.0f, 4.0f);
    const float distAtten = (edgeWin * edgeWin) * rcp(1.0f + falloffExp * normD2 * 2.75f);
    if (distAtten <= 1e-5f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }

    const float invDist = rsqrt(max(distSq, 1e-6f));
    outDist = distSq * invDist;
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

    const float NdotL = saturate(unnormNdotL * invDist);
    float3 totalLit = float3(0.0f, 0.0f, 0.0f);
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
    }
    else
    {
        if (NdotL > 1e-4f)
        {
            const float3 diffTerm = baseAlbedo * NdotL;
            float3 specTerm = float3(0.0f, 0.0f, 0.0f);
            const float bpGloss = saturate(1.0f - roughness);
            if (bpGloss > 1e-4f)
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
    }
    outTargetPdf = dot(max(totalLit, 0.0f), float3(0.2126f, 0.7152f, 0.0722f));
    return max(totalLit, 0.0f);
}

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
    out float3 outAlbedo,
    out float outRoughness,
    out float outMetallic,
    out bool outIsPbr,
    out bool outIsRigged)
{
    outHitWorldPos = float3(0.0f, 0.0f, 0.0f);
    outHitCamRel = float3(0.0f, 0.0f, 0.0f);
    outWorldN = float3(0.0f, 0.0f, 1.0f);
    outViewDir = float3(0.0f, 0.0f, 1.0f);
    outViewDist = 0.0f;
    outAlbedo = float3(0.18f, 0.18f, 0.18f);
    outRoughness = 0.5f;
    outMetallic = 0.0f;
    outIsPbr = false;
    outIsRigged = false;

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
    const float3 hitWorldPos  = unprojectDxrPoint(ndcXy, rawDepth);
    const float3 viewRayVec = hitWorldPos - nearWorldPos;
    const float viewDist = sqrt(max(dot(viewRayVec, viewRayVec), 1e-8f));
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
            const float gbufMetal = float((pFlags8 >> 6u) & 3u) * (1.0f / 3.0f);
            outMetallic = outIsPbr ? gbufMetal : 0.0f;
        }
    }
    return true;
}
)") + std::string(R"(
bool restirIsSlotChanged(uint li)
{
    const uint word = li >> 5u;
    const uint bit  = 1u << (li & 31u);
    const uint m = (word == 0u) ? uDxrRestirSlotChangedMask.x
                 : (word == 1u) ? uDxrRestirSlotChangedMask.y
                 : (word == 2u) ? uDxrRestirSlotChangedMask.z
                                : uDxrRestirSlotChangedMask.w;
    return (m & bit) != 0u;
}

float3 restirShadowRayOrigin(float3 hitWorldPos, float3 worldN, float3 viewDir, float3 lightDir, float viewDist, bool isRigged)
{
    const float ndotv = saturate(dot(worldN, viewDir));
    const float clampedDist = min(viewDist, 32.0f);
    const float baseBias = isRigged
        ? clamp((0.003f + 0.005f * (1.0f - ndotv)) * clampedDist, 0.030f, 0.065f)
        : clamp((0.0015f + 0.0025f * (1.0f - ndotv)) * clampedDist, 0.012f, 0.045f);
    return hitWorldPos + worldN * baseBias + lightDir * (isRigged ? 0.012f : 0.004f);
}

bool restirInTop4(uint li, uint packedTop4)
{
    return (li == (packedTop4 & 0xFFu)) ||
           (li == ((packedTop4 >> 8u) & 0xFFu)) ||
           (li == ((packedTop4 >> 16u) & 0xFFu)) ||
           (li == ((packedTop4 >> 24u) & 0xFFu));
}

bool restirSameTop4Set(uint a, uint b)
{
    if (a == b)
    {
        return true;
    }
    return restirInTop4(a & 0xFFu, b) &&
           restirInTop4((a >> 8u) & 0xFFu, b) &&
           restirInTop4((a >> 16u) & 0xFFu, b) &&
           restirInTop4((a >> 24u) & 0xFFu, b);
}

// Wildfire R154c + Fas 3 S2: Exact frustum + cone + cookie aware Top-4 deterministic scan over
// the pixel's 16x9x24 cluster light list when clustered forward is active (eliminating O(128) scans).
uint restirFindDeterministicTop4Lights(
    uint lightCount,
    bool useClustered,
    uint clusterOffset,
    uint effCount,
    float3 posCamRel,
    float3 N)
{
    uint  topIds[4] = { 0xFFu, 0xFFu, 0xFFu, 0xFFu };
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
        if (unnormNdotL <= 0.0f && projAmb <= 1e-4f) { continue; }
        const float invD = rsqrt(max(distSq, 1e-6f));
        const float dist = distSq * invD;
        const float3 L = toL * invD;
        const float normD2 = saturate(distSq * rcp(max(radSq, 1e-8f)));
        const float edgeWin = 1.0f - normD2;
        const float dAtten = (edgeWin * edgeWin) * rcp(1.0f + clamp(lt.colorLinearAndFalloff.w, 0.0f, 4.0f) * normD2 * 2.75f);
        const float baseLuma = dot(max(lt.colorLinearAndFalloff.rgb, 0.0f), float3(0.2126f, 0.7152f, 0.0722f));
        const float baseScore = baseLuma * dAtten * max(saturate(unnormNdotL * invD), projAmb * 0.55f);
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
        const float score = dot(effCol, float3(0.2126f, 0.7152f, 0.0722f)) * max(saturate(unnormNdotL * invD), projAmb * 0.55f);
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
    return (topIds[0] & 0xFFu) |
           ((topIds[1] & 0xFFu) << 8u) |
           ((topIds[2] & 0xFFu) << 16u) |
           ((topIds[3] & 0xFFu) << 24u);
}
)") + std::string(R"(
[numthreads(8, 8, 1)]
void CSRestirDiTemporalMain(uint3 dtid : SV_DispatchThreadID)
{
    const uint depthSlot = (uDepthSrvSlot != 0u) ? min(uDepthSrvSlot, 32767u) : 8201u;
    const uint thinSlot  = (uThinGBufSrvSlot != 0u) ? min(uThinGBufSrvSlot, 32767u) : 8202u;
    RWTexture2D<uint4> uRestirTemp = ResourceDescriptorHeap[uSrvHeapFrameBase + 8243u];

    uint vpW = uViewportWidth;
    uint vpH = uViewportHeight;
    if (vpW == 0u || vpH == 0u) { uRestirTemp.GetDimensions(vpW, vpH); }
    if (dtid.x >= vpW || dtid.y >= vpH || vpW == 0u || vpH == 0u) { return; }

    const uint lightCount = min(uint(max(uDxrRestirParams0.x, 0.0f) + 0.5f), 128u);
    const uint activeLightCount = (uDxrSoftShadowParams.z > 0.5f)
        ? min(uint(uDxrSoftShadowParams.z + 0.5f), lightCount)
        : lightCount;
    float3 hitWorldPos, hitCamRel, worldN, viewDir, baseAlbedo;
    float viewDist, roughness, metallic;
    bool isPbr, isRigged;
    if (lightCount == 0u || !restirLoadPrimarySurface(
            dtid.xy, vpW, vpH, depthSlot, thinSlot,
            hitWorldPos, hitCamRel, worldN, viewDir, viewDist,
            baseAlbedo, roughness, metallic, isPbr, isRigged))
    {
        uRestirTemp[dtid.xy] = uint4(0x000000FFu, 0xFFFFFFFFu, 0u, 0u);
        return;
    }

    const uint geoHint = restirPackGeoHint(viewDist, worldN);
    uint rng = (dtid.x * 1973u) ^ (dtid.y * 9277u) ^ (uDxrFlags.w * 26699u) ^ 0xA511E9B3u;

    // 1. Wildfire R154c Hybrid Top-4: Deterministically select exact global Top-4 local lights by true
    // targetPdf (exact projector frustum + cookie + BRDF), shading up to 4 overlapping club lights with
    // 100% noise-free, flicker-free shadows and streaming only residual lights #5..#128 into ReSTIR DI.
    uint packedTop4 = 0xFFFFFFFFu;
    uint initLight = 0xFFu;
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
        const bool reverseZCl = ((uDxrFlags.x & 1u) != 0u);
        const float3 camAxisNear = unprojectDxrPoint(float2(0.0f, 0.0f), reverseZCl ? 1.0f : 0.0f);
        const float3 camAxisMid  = unprojectDxrPoint(float2(0.0f, 0.0f), 0.5f);
        const float3 camFwd      = normalize(camAxisMid - camAxisNear);
        const float viewZ        = max(dot(hitCamRel, camFwd), 0.0f);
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
            uRestirTemp[dtid.xy] = uint4(0x000000FFu, 0xFFFFFFFFu, 0u, geoHint);
            return;
        }
    }
    StructuredBuffer<uint> gClusterLightIndex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8234u];

    const bool exactEnum = useClustered ? (effCount <= 32u) : (activeLightCount <= 32u);
    if (exactEnum)
    {
        uint   topIds[4]   = { 0xFFu, 0xFFu, 0xFFu, 0xFFu };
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
                li, hitCamRel, worldN, viewDir, baseAlbedo, roughness, metallic, isPbr,
                cL, cDist, cClear, cPdf);
            if (cPdf <= 1e-7f) { continue; }

            uint   resId    = 0xFFu;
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
            if (resId != 0xFFu && resPdf > 1e-7f)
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
        packedTop4 =
            (topIds[0] & 0xFFu) |
            ((topIds[1] & 0xFFu) << 8u) |
            ((topIds[2] & 0xFFu) << 16u) |
            ((topIds[3] & 0xFFu) << 24u);
    }
    else
    {
        packedTop4 = restirFindDeterministicTop4Lights(lightCount, useClustered, clusterOffset, effCount, hitCamRel, worldN);
        if (((packedTop4 >> 24u) & 0xFFu) != 0xFFu)
        {
            const float invSourceScale = float(effCount) / 16.0f;
            [loop]
            for (uint ci = 0u; ci < 16u; ++ci)
            {
                const uint idx = min((ci * effCount + (restirNextRand(rng) % effCount)) / 16u, effCount - 1u);
                const uint li = useClustered ? gClusterLightIndex[clusterOffset + idx] : idx;
                if (li >= lightCount || restirInTop4(li, packedTop4)) { continue; }
                float3 cL;
                float cDist, cClear, cPdf;
                (void)evalRestirLightContribution(
                    li, hitCamRel, worldN, viewDir, baseAlbedo, roughness, metallic, isPbr,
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
    float initW = (initLight != 0xFFu && initTargetPdf > 1e-6f)
        ? min(initWSum / initTargetPdf, 512.0f)
        : 0.0f;

    // 2. Initial residual visibility check: discard occluded candidates before reservoir sharing.
    if (initLight != 0xFFu && initW > 0.0f)
    {
        const float3 shOrig = restirShadowRayOrigin(hitWorldPos, worldN, viewDir, initL, viewDist, isRigged);
        const float initEmitRad = clamp((initClear > 0.01f ? initClear * 0.45f : 0.06f) * uDxrSoftShadowParams.x, 0.0f, 0.22f);
        const float initVis = traceDxrPunctualShadowVis(
            shOrig, initL, initDist, initClear, 12u,
            dxrSampleOwenSobol2D(dtid.xy, uDxrFlags.w, 11u), initEmitRad);
        if (initVis <= 0.02f)
        {
            initW = 0.0f;
        }
    }

    // 3. Temporal Reservoir Reuse on residual lights (#5..#128) with 128-bit slotChangedMask & specular guards.
    uint outLight = initLight;
    float outPdf = initTargetPdf;
    float combWSum = (initLight != 0xFFu) ? (initTargetPdf * initW) : 0.0f;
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
                else if (!restirInTop4(prevLight, packedTop4) &&
                         !restirIsSlotChanged(prevLight) &&
                         isfinite(prevW) && prevW >= 0.0f)
                {
                    float3 pL;
                    float pDist, pClear, pCurrPdf;
                    (void)evalRestirLightContribution(
                        prevLight, hitCamRel, worldN, viewDir, baseAlbedo, roughness, metallic, isPbr,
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

    const uint packedX =
        (outLight & 0xFFu) |
        ((min(outM, 16u) & 0xFFu) << 8u) |
        ((f32tof16(clamp(outPdf, 0.0f, 65000.0f)) & 0xFFFFu) << 16u);
    const uint packedZ =
        (f32tof16(clamp(outW, 0.0f, 65000.0f)) & 0xFFFFu) |
        ((f32tof16(clamp(resMaxWSum, 0.0f, 65000.0f)) & 0xFFFFu) << 16u);
    uRestirTemp[dtid.xy] = uint4(packedX, packedTop4, packedZ, geoHint);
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

    uint vpW = uViewportWidth;
    uint vpH = uViewportHeight;
    if (vpW == 0u || vpH == 0u) { uRestirOut.GetDimensions(vpW, vpH); }
    if (dtid.x >= vpW || dtid.y >= vpH || vpW == 0u || vpH == 0u) { return; }

    const uint lightCount = min(uint(max(uDxrRestirParams0.x, 0.0f) + 0.5f), 128u);
    const uint activeLightCount = (uDxrSoftShadowParams.z > 0.5f)
        ? min(uint(uDxrSoftShadowParams.z + 0.5f), lightCount)
        : lightCount;
    const bool fullEnum = (activeLightCount <= 32u);
    float3 hitWorldPos, hitCamRel, worldN, viewDir, baseAlbedo;
    float viewDist, roughness, metallic;
    bool isPbr, isRigged;
    if (lightCount == 0u || !restirLoadPrimarySurface(
            dtid.xy, vpW, vpH, depthSlot, thinSlot,
            hitWorldPos, hitCamRel, worldN, viewDir, viewDist,
            baseAlbedo, roughness, metallic, isPbr, isRigged))
    {
        uRestirHist[dtid.xy] = uint4(0xFFFFu, 0u, 0u, 0u);
        uRestirOut[dtid.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    const uint geoHint = restirPackGeoHint(viewDist, worldN);
    const uint4 cPack = tRestirTemp.Load(int3(dtid.xy, 0));
    const uint cLight = cPack.x & 0xFFu;
    const uint cM = max((cPack.x >> 8u) & 0xFFu, 1u);
    const float cPdf = f16tof32((cPack.x >> 16u) & 0xFFFFu);
    const uint cTop4 = cPack.y;
    const float cW = f16tof32(cPack.z & 0xFFFFu);
    const float cMaxWSum = f16tof32((cPack.z >> 16u) & 0xFFFFu);

    // Part 1: Deterministic Exact Top-4 Direct Shadowing (100% noise-free, zero flicker on camera/avatar motion).
    float3 outHdr = float3(0.0f, 0.0f, 0.0f);
    [unroll]
    for (uint ti = 0u; ti < 4u; ++ti)
    {
        const uint tLight = (cTop4 >> (ti * 8u)) & 0xFFu;
        if (tLight >= lightCount)
        {
            break;
        }
        float3 tL;
        float tDist, tClear, tPdf;
        const float3 tRgb = evalRestirLightContribution(
            tLight, hitCamRel, worldN, viewDir, baseAlbedo, roughness, metallic, isPbr,
            tL, tDist, tClear, tPdf);
        if (tPdf > 1e-7f)
        {
            const float3 shOrig = restirShadowRayOrigin(hitWorldPos, worldN, viewDir, tL, viewDist, isRigged);
            const float tEmitRad = clamp((tClear > 0.01f ? tClear * 0.45f : 0.06f) * uDxrSoftShadowParams.x, 0.0f, 0.22f);
            const float tVis = traceDxrPunctualShadowVis(
                shOrig, tL, tDist, tClear, 16u,
                dxrSampleOwenSobol2D(dtid.xy, uDxrFlags.w, 12u + ti), tEmitRad);
            if (tVis > 0.01f)
            {
                outHdr += tRgb * tVis;
            }
        }
    }

    // Part 2: Exact Domain-Matched Balance-Heuristic Pairwise MIS Spatial Reuse for residual lights #5..#128.
    uint winLight = 0xFFFFu;
    float winPdf = 0.0f;
    float finalW = 0.0f;
    uint totalM = cM;

    // I12b: In RIS mode (>32 active lights), allow pixels with an empty center reservoir to borrow
    // valid residual lights from neighbors whenever Top-4 is full (residual lights #5+ can exist).
    const bool hasFullTop4 = ((cTop4 >> 24u) & 0xFFu) < lightCount;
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
            const uint nbLight = nbPack.x & 0xFFu;
            const uint nbM = (nbPack.x >> 8u) & 0xFFu;
            const float nbStoredPdf = f16tof32((nbPack.x >> 16u) & 0xFFFFu);
            const uint nbTop4 = nbPack.y;
            const float nbW = f16tof32(nbPack.z & 0xFFFFu);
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
                    nbLight, hitCamRel, worldN, viewDir, baseAlbedo, roughness, metallic, isPbr,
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
                    }
                }
                float3 cNbL;
                float cNbDist, cNbClear, cPdfAtNb;
                (void)evalRestirLightContribution(
                    cLight, nbCamRels[vi], nbNormals[vi], nbViewDir, nbAlbedo, nbRoughs[vi], nbMetallic, nbIsPbr,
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
                winLight, hitCamRel, worldN, viewDir, baseAlbedo, roughness, metallic, isPbr,
                winL, winDist, winClear, winShadePdf);
            if (winShadePdf > 1e-6f)
            {
                const float3 shOrig = restirShadowRayOrigin(hitWorldPos, worldN, viewDir, winL, viewDist, isRigged);
                const float winEmitRad = clamp((winClear > 0.01f ? winClear * 0.45f : 0.06f) * uDxrSoftShadowParams.x, 0.0f, 0.22f);
                const float vis = traceDxrPunctualShadowVis(
                    shOrig, winL, winDist, winClear, 16u,
                    dxrSampleOwenSobol2D(dtid.xy, uDxrFlags.w, 18u), winEmitRad);
                if (vis > 0.01f)
                {
                    float3 resRgb = shadeRgb * (vis * finalW);
                    const float resLuma = dot(resRgb, float3(0.2126f, 0.7152f, 0.0722f));
                    if (resLuma > 12.0f)
                    {
                        resRgb *= (12.0f / resLuma);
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
)") + std::string(R"(
    // Fas 3 S1: Emissive surfaces as shadowed area-light proxies (1-sample RIS over top 32 emitters).
    const uint emCount = min(uint(max(uDxrWaterParams.w, 0.0f) + 0.5f), 32u);
    if (emCount > 0u)
    {
        StructuredBuffer<DxrGpuEmissiveLight> gEmissiveLights = ResourceDescriptorHeap[uSrvHeapFrameBase + 8197u];
        const uint dxrSamplerBankBaseEm = min(uSrvHeapFrameBase >> 15u, 2u) * 16u;
        SamplerState sClampEm = SamplerDescriptorHeap[dxrSamplerBankBaseEm + 8u];
        uint emRng = dxrSobolHash32(dtid.x ^ (dtid.y * 1973u) ^ (uDxrFlags.w * 9277u) ^ 0x51A7u);

        float emWeightSum = 0.0f;
        float emWinTarget = 0.0f;
        float3 emWinRgb = float3(0.0f, 0.0f, 0.0f);
        float3 emWinL = float3(0.0f, 0.0f, 1.0f);
        float emWinDist = 0.0f;
        float emWinClear = 0.0f;

        for (uint ei = 0u; ei < emCount; ++ei)
        {
            const DxrGpuEmissiveLight em = gEmissiveLights[ei];
            const float eRad = em.posCamRelAndRadius.w;
            const float eClear = em.colorAndClearance.w;
            if (eRad <= 1e-3f) { continue; }
            const float3 toEm = em.posCamRelAndRadius.xyz - hitCamRel;
            const float dSq = dot(toEm, toEm);
            const float minDist = eClear + 0.08f;
            if (dSq <= minDist * minDist || dSq >= eRad * eRad) { continue; }
            const float invD = rsqrt(dSq);
            const float3 eL = toEm * invD;
            const float ndl = dot(worldN, eL);
            if (ndl <= 1e-4f) { continue; }

            float3 eCol = max(em.colorAndClearance.rgb, 0.0f);
            const uint eTexSlot = em.texSlotAndFlags.x;
            if (eTexSlot >= 6u && eTexSlot < 32768u)
            {
                Texture2D<float4> emTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + eTexSlot)];
                const float4 emS = emTex.SampleLevel(sClampEm, float2(0.5f, 0.5f), 9.0f);
                const float3 emLin = dxrSrgbToLinearRgb(saturate(emS.rgb));
                const float emMask = ((em.texSlotAndFlags.y & 1u) != 0u) ? 1.0f : saturate(emS.a);
                eCol *= emLin * emMask;
            }
            const float normD2 = saturate(dSq * rcp(max(eRad * eRad, 1e-6f)));
            const float edgeWin = 1.0f - normD2;
            const float dAtten = (edgeWin * edgeWin) * rcp(1.0f + dSq * 0.45f);
            const float areaScale = clamp(0.90f * eClear, 0.12f, 2.0f);
            const float3 eRadEff = eCol * (dAtten * areaScale);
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
                eLit = clamp(ndl * (dc * (1.0f / 3.14159265f) * (1.0f - F) + F * (D * Vis)), 0.0f, 8.0f) * eRadEff;
            }
            else
            {
                eLit = (baseAlbedo * (ndl * 0.35f)) * eRadEff;
            }
            const float targetPdf = dot(eLit, float3(0.2126f, 0.7152f, 0.0722f));
            if (targetPdf <= 1e-5f) { continue; }
            emWeightSum += targetPdf;
            if (restirRand01(emRng) * emWeightSum < targetPdf)
            {
                emWinTarget = targetPdf;
                emWinRgb = eLit;
                emWinL = eL;
                emWinDist = dSq * invD;
                emWinClear = eClear;
            }
        }

        if (emWinTarget > 1e-5f && emWeightSum > 0.0f)
        {
            const float3 shOrigEm = restirShadowRayOrigin(hitWorldPos, worldN, viewDir, emWinL, viewDist, isRigged);
            const float eBackoff = max(emWinClear + 0.05f, 0.08f);
            const float eSoftRad = clamp(emWinClear * 0.45f, 0.08f, 0.65f);
            const float eVis = traceDxrPunctualShadowVis(
                shOrigEm, emWinL, emWinDist, eBackoff, 12u,
                dxrSampleOwenSobol2D(dtid.xy, uDxrFlags.w, 17u), eSoftRad, true);
            if (eVis > 0.01f)
            {
                const float risW = min(emWeightSum / emWinTarget, 16.0f);
                float3 emHdr = emWinRgb * (eVis * risW);
                const float emLumaOut = dot(emHdr, float3(0.2126f, 0.7152f, 0.0722f));
                if (emLumaOut > 3.5f)
                {
                    emHdr *= (3.5f / emLumaOut);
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
    const float3 cAlb = hasPrimAlb
        ? max(dxrSrgbToLinearRgb(saturate(tPrimAlb.Load(int3(px, 0)).rgb)), float3(0.06f, 0.06f, 0.06f))
        : float3(1.0f, 1.0f, 1.0f);
    const float3 cDemod = all(isfinite(cSample)) ? min(max(cSample.rgb, 0.0f) / cAlb, float3(40.0f, 40.0f, 40.0f)) : float3(0.0f, 0.0f, 0.0f);
    const float3 lumaW = float3(0.2126f, 0.7152f, 0.0722f);

    // Phase 2 (ReBLUR): 3x3 demodulated neighborhood moments for firefly clamp & variance-guided edge stopping.
    float m1L = 0.0f;
    float m2L = 0.0f;
    float mW  = 0.0f;
    [unroll]
    for (int fy = -1; fy <= 1; ++fy)
    {
        [unroll]
        for (int fx = -1; fx <= 1; ++fx)
        {
            const int2 nb = clamp(px + int2(fx, fy), int2(0, 0), maxC);
            const float nbD = tDepth.Load(int3(nb, 0));
            if (reverseZ ? (nbD <= 1e-6f) : (nbD >= 0.999999f)) { continue; }
            const float depthDiff = abs(nbD - rawD) / max(abs(rawD), 1e-4f);
            if (depthDiff > 0.035f) { continue; }
            const float4 nbCol = tRawDi.Load(int3(nb, 0));
            if (!all(isfinite(nbCol))) { continue; }
            const float3 nbAlb = hasPrimAlb
                ? max(dxrSrgbToLinearRgb(saturate(tPrimAlb.Load(int3(nb, 0)).rgb)), float3(0.06f, 0.06f, 0.06f))
                : float3(1.0f, 1.0f, 1.0f);
            const float3 nbDemod = min(max(nbCol.rgb, 0.0f) / nbAlb, float3(40.0f, 40.0f, 40.0f));
            const float l = dot(nbDemod, lumaW);
            m1L += l;
            m2L += l * l;
            mW += 1.0f;
        }
    }
    const float meanL = (mW > 0.5f) ? (m1L / mW) : dot(cDemod, lumaW);
    const float stdL  = sqrt(max((mW > 0.5f) ? (m2L / mW - meanL * meanL) : 0.0f, 0.0f));
    const float fireflyCap = max(meanL + 3.0f * stdL, 0.35f);
    const float cLuma = dot(cDemod, lumaW);
    const float3 cClamped = (cLuma > fireflyCap) ? (cDemod * (fireflyCap / cLuma)) : cDemod;
    const float sigmaL = 2.4f * stdL + 0.06f;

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
            const float wN = pow(saturate(dot(nbN, cN)), 28.0f);
            const float wR = exp(-abs(saturate(nbThin.b) - cRough) * 6.5f);
            const float wD = exp(-depthDiff * 65.0f);
            const float4 nbCol = tRawDi.Load(int3(nb, 0));
            if (!all(isfinite(nbCol))) { continue; }
            const float3 nbAlb = hasPrimAlb
                ? max(dxrSrgbToLinearRgb(saturate(tPrimAlb.Load(int3(nb, 0)).rgb)), float3(0.06f, 0.06f, 0.06f))
                : float3(1.0f, 1.0f, 1.0f);
            float3 nbDemod = min(max(nbCol.rgb, 0.0f) / nbAlb, float3(40.0f, 40.0f, 40.0f));
            const float nbL = dot(nbDemod, lumaW);
            if (nbL > fireflyCap) { nbDemod *= (fireflyCap / nbL); }
            const float wL = exp(-abs(min(nbL, fireflyCap) - min(cLuma, fireflyCap)) / sigmaL);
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
        const float alpha = max(rcp(prevW + 1.0f), 0.10f);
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
    const uint dxrAlphaCapSecondaryRaw = (uDxrFlags.x >> 16u) & 0xFFu;
    const uint maxReflSteps = (dxrAlphaCapPrimaryRaw >= 6u) ? min(dxrAlphaCapPrimaryRaw, 48u) : 12u;
    const uint maxSecSteps = (dxrAlphaCapSecondaryRaw >= 4u) ? min(dxrAlphaCapSecondaryRaw, 24u) : 8u;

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

    float4 hitExtras = float4(0.0f, 0.0f, 0.0f, 0.0f);
    if ((uDxrFlags.z & 1u) != 0u && hitInstId < uInstanceCount)
    {
        StructuredBuffer<float4> gExtras = ResourceDescriptorHeap[uSrvHeapFrameBase + 8231u];
        hitExtras = gExtras[hitInstId];
    }

    float3 sunDir = uDxrSunDirAndMaxDist.xyz;
    const float sunLenSq = dot(sunDir, sunDir);
    sunDir = (sunLenSq > 1e-8f) ? (sunDir * rsqrt(sunLenSq)) : float3(0.0f, 0.0f, 1.0f);
    const float hitNdotL = max(dot(hitN, sunDir), 0.0f);
    float hitSunVis = 0.0f;
    if (hitNdotL > 0.0f && (uDxrFlags.x & 32u) != 0u)
    {
        hitSunVis = 1.0f;
        RayDesc sRay;
        sRay.Origin = hitPos + hitN * max(0.02f, 0.003f * hitT);
        sRay.Direction = sunDir;
        sRay.TMin = 0.015f;
        sRay.TMax = maxShadowDist;

        FIREDODO_RAYQUERY rqS;
        rqS.TraceRayInline(gSceneTlas, RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | FIREDODO_RAY_FLAG_SEC_OMM, 0x02u, sRay);
        uint sSteps = 0u;
        while (rqS.Proceed() && sSteps < maxSecSteps)
        {
            ++sSteps;
            if (rqS.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE)
            {
                if (evaluateDxrCandidateAlphaPassed(
                        rqS.CandidateInstanceID(),
                        rqS.CandidatePrimitiveIndex(),
                        rqS.CandidateTriangleBarycentrics(),
                        rqS.CandidateObjectToWorld3x4(),
                        0.5f))
                {
                    rqS.CommitNonOpaqueTriangleHit();
                }
            }
        }
        if (rqS.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
        {
            hitSunVis = 0.0f;
        }
    }

    const uint dxrSamplerBankBase = min(uSrvHeapFrameBase >> 15u, 2u) * 16u;
    SamplerState sClamp = SamplerDescriptorHeap[dxrSamplerBankBase + 8u];
    TextureCube<float4> irrProbe = ResourceDescriptorHeap[uSrvHeapFrameBase + 8205u];
    TextureCube<float4> reflProbe = ResourceDescriptorHeap[uSrvHeapFrameBase + 8198u];
    const float irrScale = (uDxrSoftShadowParams.w >= 0.0f) ? min(uDxrSoftShadowParams.w, 2.0f) : 0.5f;
    const float3 probeIrr = max(irrProbe.SampleLevel(sClamp, hitN, 0.0f).rgb * irrScale, float3(0.0f, 0.0f, 0.0f));
    const float3 probeBounce = max(reflProbe.SampleLevel(sClamp, hitN, 4.0f).rgb, float3(0.0f, 0.0f, 0.0f));
    const float3 probeAmb = max(probeIrr, probeBounce * 0.65f);
    const float3 sunRad = max(uDxrIndirectParams.yzw, float3(0.0f, 0.0f, 0.0f));
    const float3 sunRgb = sunRad * (hitNdotL * hitSunVis * 0.75f);
    const float dayScale = saturate(max(sunRad.r, max(sunRad.g, sunRad.b)));
    const float skyFill = (hitN.z * 0.5f + 0.5f) * 0.22f * dayScale;
    float3 amb = (hitSunVis < 0.01f)
        ? max(skyFill.xxx, probeAmb * 0.85f + skyFill.xxx * 0.55f)
        : (skyFill.xxx + probeAmb * 0.25f);
    const float3 hitPunctual = evaluateDxrPunctualLightsAtHit(hitPos, hitN, 12u, bestPx, uDxrFlags.w, 11u);
    if (((uDxrRadCacheParams.z & 2u) != 0u) && (uDxrRadCacheParams.x > 0u))
    {
        const float4 rC = dxrRadCacheLookup(hitPos, hitN, uDxrCameraOriginAndRoughCut.xyz);
        if (rC.a > 0.01f)
        {
            const float3 rInd = max(rC.rgb - (sunRgb + hitPunctual), float3(0.0f, 0.0f, 0.0f)) * rC.a;
            amb = max(amb, amb * 0.50f + rInd * 0.85f);
        }
    }
    const float hitMetal = saturate(hitExtras.w * hitOrmMetal);
    const float3 hitEmissive = max(hitExtras.xyz, float3(0.0f, 0.0f, 0.0f)) * hitEmTexRgb;
    const float3 hitDiff = max(hitAlb.rgb, float3(0.0f, 0.0f, 0.0f)) * (1.0f - hitMetal * 0.85f);
    float3 shaded = hitDiff * (sunRgb + amb + hitPunctual) + hitEmissive;
    const float shLuma = dot(shaded, float3(0.2126f, 0.7152f, 0.0722f));
    if (shLuma > 12.0f)
    {
        shaded *= (12.0f / shLuma);
    }
    const float hitFade = 1.0f - smoothstep(wMaxDist * 0.72f, wMaxDist, hitT);
    uWaterHalfOut[dtid.xy] = float4(all(isfinite(shaded)) ? max(shaded, 0.0f) : float3(0.0f, 0.0f, 0.0f), hitFade);
}
#endif
)");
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
    uint4 uCompConsts; // x: flags (1=ptReplaceIndirect, 2=hasOptDepth, 4=hasRasterSplit, 8=rawDiffGi, 16=hasWaterRt, 16..23=minDiffRatioQ8), y: w, z: h, w: hasDiffGi
};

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
                    ++validRNb;
                }
            }
        }
        if (validRNb >= 4u)
        {
            const float invRN = rcp(float(validRNb));
            const float meanRL = sumRL * invRN;
            const float stdRL = sqrt(max(sumRL2 * invRN - meanRL * meanRL, 0.0f));
            const float curRL = dot(effRestirRgb, lwR);
            const float maxRL = meanRL + 1.75f * stdRL + 0.008f;
            if (curRL > maxRL && curRL > 1e-5f)
            {
                effRestirRgb *= (maxRL / curRL);
            }
        }
    }
)") + std::string(R"(
    if (ptReplaceIndirect)
    {
        // Phase 2 (F1): Per-pixel independent diffuse GI & specular IBL replacement via signed additive HDR delta.
        // Untraced pixels (sky, mirrors, rough specular) keep exact raster indirect terms (delta = 0).
        float3 deltaDiff = float3(0.0f, 0.0f, 0.0f);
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
                if (validNb >= 4u)
                {
                    const float invN = rcp(float(validNb));
                    const float meanL = sumL * invN;
                    const float stdL = sqrt(max(sumL2 * invN - meanL * meanL, 0.0f));
                    const float rtLuma = dot(rtDiff, lw);
                    const float maxAllowed = max(min(meanL + 1.5f * stdL + 0.003f, maxNbL * 1.15f + 0.004f), minNbL);
                    if (rtLuma > maxAllowed && rtLuma > 1e-5f)
                    {
                        rtDiff *= (maxAllowed / rtLuma);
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
                // Daylight-aware multi-bounce ambient floor (0.20 night/clubs, 0.52 full sun) matching
                // lit_classic.cpp overlayIndirectOcc so foliage canopies stay natural and alpha-blend
                // terrain/sand overlays match opaque shadows seamlessly across polygon edges.
                deltaDiff = max(rtDiff, rasterDiff * minDiffRatio) - rasterDiff;
            }
        }
        float3 deltaSpec = float3(0.0f, 0.0f, 0.0f);
        const bool reflValid = (safeRefl.a < 0.0f) || (safeRefl.a >= 0.005f);
        if (reflValid)
        {
            const float3 rtSpec = max(safeRefl.rgb, float3(0.0f, 0.0f, 0.0f));
            const float4 rasterSpecSample = hasRasterSplit
                ? tRasterSpecIbl.Load(int3(center, 0))
                : float4(0.0f, 0.0f, 0.0f, 0.0f);
            if (!hasRasterSplit)
            {
                deltaSpec = rtSpec;
            }
            else if (rasterSpecSample.a > 0.5f)
            {
                deltaSpec = rtSpec - max(rasterSpecSample.rgb, float3(0.0f, 0.0f, 0.0f));
            }
            else if (safeRefl.a < 0.0f || safeRefl.a >= 0.50f)
            {
                // Transparent mirror-glass receiver over sky/unsplit background still receives mirror reflection
                // (smooth mirrors encode positive reflWeight ~0.98 as well as negative tiny weights).
                deltaSpec = rtSpec;
            }
        }
        const float3 outDelta = (deltaDiff + deltaSpec + effRestirRgb) * transmittance + waterRtDelta;
        return float4(outDelta, 0.0f);
    }

    // I2: Unified composite model for Hybrid (Tier 1) and bounce-off PT: when raster split targets are
    // valid, replace specular IBL via exact signed delta (rtSpec - rasterSpec) just like PT tiers so
    // mirrors/chrome never double-reflect and Auto tier transitions have zero specular brightness jump.
    float3 deltaSpecHyb = float3(0.0f, 0.0f, 0.0f);
    if (hasRasterSplit)
    {
        const bool reflValidHyb = (safeRefl.a < 0.0f) || (safeRefl.a >= 0.005f);
        if (reflValidHyb)
        {
            const float3 rtSpecHyb = max(safeRefl.rgb, float3(0.0f, 0.0f, 0.0f));
            const float4 rasterSpecSampleHyb = tRasterSpecIbl.Load(int3(center, 0));
            if (rasterSpecSampleHyb.a > 0.5f)
            {
                deltaSpecHyb = rtSpecHyb - max(rasterSpecSampleHyb.rgb, float3(0.0f, 0.0f, 0.0f));
            }
            else if (safeRefl.a < 0.0f || safeRefl.a >= 0.50f)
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
        else if (safeRefl.a >= 0.05f)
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
        ? (hasSplitDiffGi
            ? min(splitDiffRgb, float3(3.0f, 3.0f, 3.0f))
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
    uint  uPad0; // bit0=rrBypassSpec, bit1=hasHitDist, bit2=isDiffuse, bit3=hasGuide, bit4=remodulate, bit5=hasLinearHitDistR16
    float uNearZ;
    float uFarZ;
    float uMotionScaleX;
    float uMotionScaleY;
    float uInvWidth;
    float uInvHeight;
    row_major float4x4 uInvViewProj;
    row_major float4x4 uPrevViewProjForCurrCamRel;
};

Texture2D<float4>   tSrc0         : register(t0);
Texture2D<float4>   tThinGBuf     : register(t1);
Texture2D<float>    tDepth0       : register(t2);
Texture2D<float2>   tVelocity     : register(t3);
Texture2D<float4>   tPrevHist     : register(t4);
Texture2D<float>    tPrevDepth    : register(t5);
Texture2D<float4>   tHitDist      : register(t6);
Texture2D<float4>   tPrevFastHist : register(t7);
Texture2D<float2>   tPrevMoments  : register(t8);
Texture2D<float4>   tGuide        : register(t9);
Texture2D<float>    tRrHitDist    : register(t10);
SamplerState        gLinClamp     : register(s0);
RWTexture2D<float4> uOut0         : register(u0);
RWTexture2D<float>  uOutDepth     : register(u1);
RWTexture2D<float4> uOutFastHist  : register(u2);
RWTexture2D<float2> uOutMoments   : register(u3);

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
)") + std::string(R"(
[numthreads(8, 8, 1)]
void CSDxrDenoiseTemporalMain(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= uWidth || dtid.y >= uHeight)
    {
        return;
    }

    const int2 px = int2(dtid.xy);
    const int2 maxCoord = int2(max(int(uWidth) - 1, 0), max(int(uHeight) - 1, 0));
    const bool rrBypassSpecular = ((uPad0 & 1u) != 0u);
    const bool isDiffuse        = ((uPad0 & 4u) != 0u);
    const bool hasGuide         = ((uPad0 & 8u) != 0u);

    const float rawD = tDepth0.Load(int3(px, 0));
    if (dxrDenoiseIsSkyDepth(rawD))
    {
        if (!isDiffuse)
        {
            uOutDepth[px] = 1e6f;
        }
        uOut0[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        uOutFastHist[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        uOutMoments[px] = float2(0.0f, 0.0f);
        return;
    }

    const float linZ = dxrLinearizeDepth(rawD);
    if (!isDiffuse)
    {
        uOutDepth[px] = linZ;
    }

    const float4 raw = dxrSanitizeColor(tSrc0.Load(int3(px, 0)));
    const float4 gbuf = tThinGBuf.Load(int3(px, 0));
    const float rough = saturate(gbuf.b);

    if (isDiffuse)
    {
        if (raw.a <= 0.01f)
        {
            uOut0[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
            uOutFastHist[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
            uOutMoments[px] = float2(0.0f, 0.0f);
            return;
        }
    }
    else
    {
        // Bypass sharp mirrors and DLSS-RR specular pixels untouched.
        if (raw.a < 0.0f || (raw.a >= 0.05f && (rrBypassSpecular || rough <= 0.08f)))
        {
            uOut0[px] = raw;
            uOutFastHist[px] = float4(0.0f, 0.0f, 0.0f, 32.0f);
            uOutMoments[px] = float2(0.0f, 0.0f);
            return;
        }
        if (raw.a < 0.01f && dot(max(raw.rgb, 0.0f), float3(1.0f, 1.0f, 1.0f)) <= 1e-6f)
        {
            uOut0[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
            uOutFastHist[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
            uOutMoments[px] = float2(0.0f, 0.0f);
            return;
        }
    }

    const bool isRefl = (!isDiffuse && raw.a >= 0.05f);
    const float3 worldN = dxrDenoiseDecodeNormal(gbuf.xy);
    const float2 uv = (float2(px) + 0.5f) * float2(uInvWidth, uInvHeight);
    const float3 surfPosCamRel = dxrDenoiseReconstructCamRel(uv, rawD);

    const float3 centerDemodRaw = isDiffuse
        ? min(max(raw.rgb, 0.0f), float3(40.0f, 40.0f, 40.0f))
        : (isRefl ? dxrDemodSpec(raw.rgb, px, hasGuide) : max(raw.rgb, 0.0f));

    // 3x3 bilateral neighborhood moments in demodulated space for firefly clamping & ReBLUR anti-lag box.
    float3 m1 = float3(0.0f, 0.0f, 0.0f);
    float3 m2 = float3(0.0f, 0.0f, 0.0f);
    float lumaM1 = 0.0f;
    float lumaM2 = 0.0f;
    float sumW = 0.0f;
    [unroll]
    for (int dy = -1; dy <= 1; ++dy)
    {
        [unroll]
        for (int dx = -1; dx <= 1; ++dx)
        {
            const int2 nbPx = clamp(px + int2(dx, dy), int2(0, 0), maxCoord);
            const float nbRawD = tDepth0.Load(int3(nbPx, 0));
            if (dxrDenoiseIsSkyDepth(nbRawD))
            {
                continue;
            }
            const float4 nb = dxrSanitizeColor(tSrc0.Load(int3(nbPx, 0)));
            if (isDiffuse)
            {
                if (nb.a <= 0.01f) { continue; }
            }
            else
            {
                if (nb.a < 0.0f) { continue; }
                const bool nbIsRefl = (nb.a >= 0.05f);
                if (nbIsRefl != isRefl) { continue; }
            }
            const float nbLinZ = dxrLinearizeDepth(nbRawD);
            const float4 nbGbuf = tThinGBuf.Load(int3(nbPx, 0));
            const float3 nbN = dxrDenoiseDecodeNormal(nbGbuf.xy);
            const float wDepth = exp(-abs(nbLinZ - linZ) / max(linZ * 0.05f, 0.03f));
            const float wNorm = pow(saturate(dot(nbN, worldN)), 16.0f);
            const float wRough = isRefl ? exp(-abs(saturate(nbGbuf.b) - rough) * 8.0f) : 1.0f;
            const float wSpatial = (dx == 0 && dy == 0) ? 1.5f : 1.0f;
            const float w = wSpatial * wDepth * max(wNorm * wRough, (dx == 0 && dy == 0) ? 1.0f : 0.0f);
            if (w <= 1e-5f)
            {
                continue;
            }
            const float3 nbRgb = isDiffuse
                ? min(max(nb.rgb, 0.0f), float3(40.0f, 40.0f, 40.0f))
                : (isRefl ? dxrDemodSpec(nb.rgb, nbPx, hasGuide) : max(nb.rgb, 0.0f));
            const float nbL = dxrLuma(nbRgb);
            m1 += nbRgb * w;
            m2 += (nbRgb * nbRgb) * w;
            lumaM1 += nbL * w;
            lumaM2 += (nbL * nbL) * w;
            sumW += w;
        }
    }

    const float3 meanCol = (sumW > 1e-5f) ? (m1 / sumW) : centerDemodRaw;
    const float3 secondMoment = (sumW > 1e-5f) ? (m2 / sumW) : (centerDemodRaw * centerDemodRaw);
    const float3 stdCol = sqrt(max(secondMoment - meanCol * meanCol, 0.0f));
    const float meanL = (sumW > 1e-5f) ? (lumaM1 / sumW) : dxrLuma(centerDemodRaw);
    const float varSpatialL = max((sumW > 1e-5f) ? (lumaM2 / sumW - meanL * meanL) : 0.0f, 0.0f);
    const float stdL = sqrt(varSpatialL);

    // Pre-accumulation firefly clamp (ReBLUR soft luminance cap).
    const float centerRawL = dxrLuma(centerDemodRaw);
    const float fireflyCap = max(meanL + (isDiffuse ? 2.6f : 2.8f) * stdL, isDiffuse ? 0.25f : 0.35f);
    const float3 centerRgb = (centerRawL > fireflyCap && centerRawL > 1e-5f)
        ? (centerDemodRaw * (fireflyCap / centerRawL))
        : centerDemodRaw;
    const float centerL = min(centerRawL, fireflyCap);

    // Motion vector reprojection + virtual-hit specular parallax.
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
                const float virtPrevLinZ = tPrevDepth.SampleLevel(gLinClamp, blendedPrevUv, 0.0f);
                if (isfinite(virtPrevLinZ) && virtPrevLinZ < 1e5f &&
                    abs(virtPrevLinZ - linZ) <= max(linZ * 0.14f, 0.14f))
                {
                    chosenPrevUv = blendedPrevUv;
                    usingVirtualParallax = (parallaxWeight > 0.05f);
                }
            }
        }
    }

    float4 outMain = float4(centerRgb, isDiffuse ? 1.0f : saturate(raw.a));
    float4 outFast = float4(centerRgb, 1.0f);
    float2 outMom  = float2(centerL, centerL * centerL + varSpatialL);

    // 2x2 bilinear footprint sampling with camera-motion-corrected depth & class disocclusion rejection.
    if (uHistoryValid != 0u &&
        !any(isnan(chosenPrevUv)) && !any(isinf(chosenPrevUv)) &&
        chosenPrevUv.x >= 0.0005f && chosenPrevUv.x <= 0.9995f &&
        chosenPrevUv.y >= 0.0005f && chosenPrevUv.y <= 0.9995f)
    {
        const float4 prevSurfClip = mul(uPrevViewProjForCurrCamRel, float4(surfPosCamRel, 1.0f));
        const float expectedPrevZ = (isfinite(prevSurfClip.w) && prevSurfClip.w > 1e-3f) ? prevSurfClip.w : linZ;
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
        const float depthTol = usingVirtualParallax ? max(expectedPrevZ * 0.14f, 0.14f) : max(expectedPrevZ * 0.07f, 0.06f);

        float4 accMain = float4(0.0f, 0.0f, 0.0f, 0.0f);
        float4 accFast = float4(0.0f, 0.0f, 0.0f, 0.0f);
        float2 accMom  = float2(0.0f, 0.0f);
        float  accW    = 0.0f;

        [unroll]
        for (int ti = 0; ti < 4; ++ti)
        {
            const int2 tp = clamp(p00 + tapOff[ti], int2(0, 0), maxCoord);
            const float prevZ = tPrevDepth.Load(int3(tp, 0));
            if (!isfinite(prevZ) || prevZ > 1e5f || abs(prevZ - expectedPrevZ) > depthTol)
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
                : (isRefl ? (pm.a >= 0.05f && pf.a > 0.5f) : (pm.a >= 0.0f && pm.a < 0.05f && pf.a > 0.5f));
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

        if (accW > 0.10f)
        {
            const float invW = 1.0f / accW;
            const float4 prevMain = accMain * invW;
            const float4 prevFast = accFast * invW;
            const float2 prevMom  = accMom  * invW;

            const float reflMotionPx = length((chosenPrevUv - uv) * float2(float(uWidth), float(uHeight)));
            const float effMotionPx = max(length(velPx), reflMotionPx);

            // Per-pixel historyLength (1/N ramp) with motion-responsive cap on low-roughness specular.
            const float maxMainLen = isDiffuse
                ? 48.0f
                : lerp(12.0f, 28.0f, saturate(rough * 2.2f));
            const float motionDecay = lerp(1.0f, isDiffuse ? 0.80f : 0.55f, saturate(effMotionPx * (1.0f / 14.0f)));
            const float prevLen = clamp(prevFast.a, 0.0f, maxMainLen) * motionDecay;
            const float newLen = min(prevLen + 1.0f, maxMainLen);
            const float mainAlpha = max(1.0f / max(newLen, 1.0f), 1.0f / maxMainLen);

            // ReBLUR Fast History drives responsive anti-lag clamping of Main History.
            // Diffuse 1-spp cosine-hemisphere GI needs a longer fast window (10 vs 5) and a
            // variance deadzone so stationary MC noise does not prematurely trigger anti-lag resets
            // and stall convergence into blotchy clouds on flat walls.
            const float fastLen = min(prevLen + 1.0f, isDiffuse ? 10.0f : 5.0f);
            const float fastAlpha = 1.0f / max(fastLen, 1.0f);
            const float3 newFastRgb = lerp(max(prevFast.rgb, 0.0f), centerRgb, fastAlpha);

            // Dynamic anti-lag variance box centered around Fast History blended with spatial mean.
            const float3 lagAnchor = lerp(meanCol, newFastRgb, saturate((fastLen - 1.0f) * 0.30f));
            const float kSig = isDiffuse ? 3.4f : lerp(1.35f, 1.85f, saturate(rough * 2.4f));
            const float3 fastDelta = abs(newFastRgb - max(prevMain.rgb, 0.0f));
            const float boxFloor = isDiffuse ? 0.06f : 0.025f;
            const float3 boxHalf = max(kSig * stdCol, float3(boxFloor, boxFloor, boxFloor)) + fastDelta * 0.25f;
            const float3 clampedPrevMain = clamp(max(prevMain.rgb, 0.0f), max(lagAnchor - boxHalf, 0.0f), lagAnchor + boxHalf);

            // Pull main slightly faster only when Fast History diverges beyond expected MC noise (light toggle / shadow edge).
            const float fastMainDiff = dxrLuma(abs(newFastRgb - clampedPrevMain));
            const float noiseDeadzone = isDiffuse ? (0.85f * stdL + 0.04f) : (0.35f * stdL + 0.02f);
            const float excessFastDiff = max(fastMainDiff - noiseDeadzone, 0.0f);
            const float lagBoost = saturate(excessFastDiff / max(dxrLuma(lagAnchor) + 0.18f, 0.18f));
            const float maxLagAlpha = isDiffuse ? 0.22f : 0.35f;
            const float effMainAlpha = saturate(lerp(mainAlpha, max(mainAlpha, maxLagAlpha), lagBoost * (isDiffuse ? 0.60f : 0.75f)));

            const float3 newMainRgb = lerp(clampedPrevMain, centerRgb, effMainAlpha);
            const float outA = isDiffuse ? 1.0f : saturate(lerp(prevMain.a, raw.a, effMainAlpha));

            const float momAlpha = max(effMainAlpha, 0.12f);
            const float newM1 = lerp(max(prevMom.x, 0.0f), centerL, momAlpha);
            const float newM2 = lerp(max(prevMom.y, 0.0f), centerL * centerL, momAlpha);
            // Boost variance during early disocclusion ramp (< 4 frames) so Atrous smooths freshly revealed pixels cleanly.
            const float disoccVarBoost = (newLen < 4.0f) ? (varSpatialL * saturate((4.0f - newLen) * 0.35f)) : 0.0f;

            outMain = float4(newMainRgb, outA);
            outFast = float4(newFastRgb, newLen);
            outMom  = float2(newM1, max(newM2, newM1 * newM1) + disoccVarBoost);
        }
    }

    uOut0[px] = outMain;
    uOutFastHist[px] = outFast;
    uOutMoments[px] = outMom;
}
)") + std::string(R"(
[numthreads(8, 8, 1)]
void CSDxrDenoiseAtrousMain(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= uWidth || dtid.y >= uHeight)
    {
        return;
    }

    const int2 px = int2(dtid.xy);
    const int2 maxCoord = int2(max(int(uWidth) - 1, 0), max(int(uHeight) - 1, 0));
    const bool rrBypassSpecular = ((uPad0 & 1u) != 0u);
    const bool isDiffuse        = ((uPad0 & 4u) != 0u);
    const bool hasGuide         = ((uPad0 & 8u) != 0u);
    const bool remodulateOut    = ((uPad0 & 16u) != 0u);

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
    else
    {
        if (center.a < 0.0f || (center.a >= 0.05f && (rrBypassSpecular || rough <= 0.08f)))
        {
            uOut0[px] = center;
            if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
            return;
        }
        if (center.a < 0.01f && dot(max(center.rgb, 0.0f), float3(1.0f, 1.0f, 1.0f)) <= 1e-6f)
        {
            uOut0[px] = float4(0.0f, 0.0f, 0.0f, 0.0f);
            if (!remodulateOut) { uOutMoments[px] = float2(0.0f, 0.0f); }
            return;
        }
    }

    const bool isRefl = (!isDiffuse && center.a >= 0.05f);
    const float3 worldN = dxrDenoiseDecodeNormal(gbuf.xy);
    const float2 uv = (float2(px) + 0.5f) * float2(uInvWidth, uInvHeight);
    const float3 centerPos = dxrDenoiseCamRelFromLinZ(uv, linZ);
    const float3 viewDir = normalize(-centerPos + float3(0.0f, 0.0f, 1e-6f));
    const float ndotv = saturate(abs(dot(worldN, viewDir)));

    // 3x3 Gaussian variance pre-filter (SVGF / ReBLUR standard to stabilize variance edge-stopping).
    const bool fromMoments = (uStepSize <= 1u);
    float gaussVar = 0.0f;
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

    const float histLen = clamp(tPrevFastHist.Load(int3(px, 0)).a, 1.0f, 48.0f);
    const float varBoost = lerp(2.4f, 1.0f, saturate((histLen - 1.0f) * 0.25f));
    const float centerLuma = dxrLuma(center.rgb);
    const float phiLuma = isDiffuse ? 5.5f : lerp(1.6f, 2.5f, saturate(rough * 2.2f));
    const float sigmaLuma = phiLuma * sqrt(max(gaussVar * varBoost, 0.0f)) + (isDiffuse ? 0.10f : 0.025f);

    // ReBLUR contact-hardening & lobe-anisotropic footprint for specular reflections.
    float specKernelAtten = 1.0f;
    float2 anisoAxis = float2(1.0f, 0.0f);
    float anisoStrength = 0.0f;
    if (isRefl)
    {
        bool hdOk = false;
        const float hitDist = dxrLoadLinearHitDist(px, hdOk);
        const float hitFactor = hdOk ? saturate(hitDist / max(linZ + hitDist, 0.15f)) : 0.55f;
        // Contact reflections (hitDist -> 0) stay sharp; far rough reflections smooth generously.
        specKernelAtten = lerp(0.18f, 1.0f, saturate(rough * (0.30f + 1.45f * hitFactor)));
        // Grazing view-normal anisotropy: compress filter perpendicular to projected surface normal.
        const float2 nProj = worldN.xy;
        const float nProjLenSq = dot(nProj, nProj);
        if (nProjLenSq > 1e-4f)
        {
            anisoAxis = nProj * rsqrt(nProjLenSq);
            anisoStrength = (1.0f - ndotv) * (1.0f - smoothstep(0.15f, 0.60f, rough)) * 0.70f;
        }
    }

    const int stepPx = int(max(uStepSize, 1u));
    const float planeDenom = max(linZ * (isDiffuse ? 0.018f : 0.014f) * float(stepPx), 0.015f);
    const float maxDepthJump = max(linZ * 0.055f, 0.06f);
    const float depthContDenom = max(linZ * 0.035f, 0.04f);
    const float k[5] = { 0.0625f, 0.25f, 0.375f, 0.25f, 0.0625f };

    float3 sumRgb = float3(0.0f, 0.0f, 0.0f);
    float  sumA   = 0.0f;
    float  sumW   = 0.0f;
    float  sumVarW2 = 0.0f;

    [unroll]
    for (int dy = -2; dy <= 2; ++dy)
    {
        const float ky = k[dy + 2];
        [unroll]
        for (int dx = -2; dx <= 2; ++dx)
        {
            const bool isCenterTap = (dx == 0 && dy == 0);
            const int2 nbPx = clamp(px + int2(dx, dy) * stepPx, int2(0, 0), maxCoord);
            const float nbLinZ = tDepth0.Load(int3(nbPx, 0));
            if (nbLinZ > 5e5f || abs(nbLinZ - linZ) > maxDepthJump)
            {
                continue;
            }
            const float4 nb = dxrSanitizeColor(tSrc0.Load(int3(nbPx, 0)));
            if (isDiffuse)
            {
                if (nb.a <= 0.01f) { continue; }
            }
            else
            {
                if (nb.a < 0.0f) { continue; }
                const bool nbMatch = isRefl ? (nb.a >= 0.05f) : (nb.a >= 0.0f && nb.a < 0.05f);
                if (!nbMatch) { continue; }
            }

            float w = k[dx + 2] * ky;
            if (!isCenterTap)
            {
                const float4 nbGbuf = tThinGBuf.Load(int3(nbPx, 0));
                const float3 nbN = dxrDenoiseDecodeNormal(nbGbuf.xy);
                const float nbRough = saturate(nbGbuf.b);
                const float2 nbUv = (float2(nbPx) + 0.5f) * float2(uInvWidth, uInvHeight);
                const float3 nbPos = dxrDenoiseCamRelFromLinZ(nbUv, nbLinZ);
                const float planeDist = abs(dot(nbPos - centerPos, worldN));

                const float wDepth = exp(-planeDist / planeDenom) * exp(-abs(nbLinZ - linZ) / depthContDenom);
                const float wNorm = pow(saturate(dot(nbN, worldN)), isRefl ? 42.0f : 24.0f);
                const float roughSigma = lerp(0.05f, 0.14f, saturate(rough * 2.5f));
                const float wRough = isRefl ? exp(-abs(nbRough - rough) / roughSigma) : 1.0f;
                const float nbLuma = dxrLuma(nb.rgb);
                const float wLuma = exp(-abs(nbLuma - centerLuma) / sigmaLuma);

                float wAniso = 1.0f;
                if (isRefl && anisoStrength > 0.01f)
                {
                    const float2 dir2 = normalize(float2(float(dx), float(dy)));
                    const float alignN = abs(dot(dir2, anisoAxis));
                    wAniso = lerp(1.0f, 1.0f - anisoStrength, alignN * alignN);
                }

                w *= (isRefl ? specKernelAtten : 1.0f) * wAniso * wDepth * wNorm * wRough * wLuma;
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

    float3 outRgb = (sumW > 1e-5f) ? (sumRgb / sumW) : max(center.rgb, 0.0f);
    const float outA = isDiffuse
        ? 1.0f
        : (isRefl ? ((sumW > 1e-5f) ? saturate(sumA / sumW) : saturate(center.a)) : saturate(center.a));

    if (remodulateOut && hasGuide)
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
        wx[0] = 0.0675f; wx[1] = 0.4325f; wx[2] = 0.4325f; wx[3] = 0.0675f;
        wy[0] = 0.0675f; wy[1] = 0.4325f; wy[2] = 0.4325f; wy[3] = 0.0675f;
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

uint4 encodeBc7Mode6BlockWords(uint4 texels[16], bool opaqueAlpha, out int outSse)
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
            curSse += dot(err, err);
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
    uint4 bestWords = encodeBc7Mode6BlockWords(texels, opaqueBlock, mode6Sse);
    if (opaqueBlock)
    {
        int mode1Sse = 0;
        const uint4 mode1Words = encodeBc7Mode1BlockWords(texels, mode1Sse);
        if (mode1Sse < mode6Sse)
        {
            bestWords = mode1Words;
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
    const bool ignoreVertAlpha = ((uSamplerAndFlags & 8u) != 0u);
    const float a0 = ignoreVertAlpha ? 1.0f : (float((gStaticVb.Load(idx.x * 36u + 32u) >> 24u) & 0xFFu) * (1.0f / 255.0f));
    const float a1 = ignoreVertAlpha ? 1.0f : (float((gStaticVb.Load(idx.y * 36u + 32u) >> 24u) & 0xFFu) * (1.0f / 255.0f));
    const float a2 = ignoreVertAlpha ? 1.0f : (float((gStaticVb.Load(idx.z * 36u + 32u) >> 24u) & 0xFFu) * (1.0f / 255.0f));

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
