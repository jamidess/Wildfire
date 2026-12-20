// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_shaders_cull_skin.cpp
 * @brief Embedded HLSL shader sources for GPU skinning, prepass, Hi-Z, indirect cull, CSM, and cluster build (M1 split)
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_cutover_internal.h"

const char* firedodoGetGpuSkinningComputeHlsl() noexcept
{
    static const char* const kGpuSkinningComputeHlsl = R"(
cbuffer SkinDispatchCB : register(b0)
{
    uint gJobCount;
    uint gMaxVertsPerJob;
    uint gTotalOutVerts;
    uint gFlags;
};

struct GpuSkinJob32
{
    uint bindBaseVert;
    uint vertexCount;
    uint outSkinnedBaseVert;
    uint currPaletteRowOffset;
    uint prevPaletteRowOffset;
    uint maxPaletteJoints;
    uint jobIdxOffset;
    uint pad1;
};

struct GpuRiggedBindVertex64
{
    float3 pos;
    uint   colorPacked;
    float3 norm;
    uint   jointsPacked;
    float2 uv;
    uint2  pad;
    float4 weights;
};

StructuredBuffer<GpuSkinJob32>         gSkinJobs           : register(t0);
ByteAddressBuffer                      gBindVerts          : register(t1);
StructuredBuffer<float4>               gCurrBonePalette    : register(t2);
StructuredBuffer<float4>               gPrevBonePalette    : register(t3);
RWByteAddressBuffer                    gOutSkinnedVerts36B : register(u0);
RWStructuredBuffer<float4>             gOutPrevSkinnedPos  : register(u1);

float3 decodeOctNormalSnorm16x2(uint packed)
{
    const int sx = int(packed << 16u) >> 16;
    const int sy = int(packed) >> 16;
    float2 e = clamp(float2(float(sx), float(sy)) * (1.0f / 32767.0f), -1.0f, 1.0f);
    float3 n = float3(e.x, e.y, 1.0f - abs(e.x) - abs(e.y));
    if (n.z < 0.0f)
    {
        const float2 s = float2(n.x >= 0.0f ? 1.0f : -1.0f, n.y >= 0.0f ? 1.0f : -1.0f);
        n.xy = (1.0f - abs(n.yx)) * s;
    }
    const float nLenSq = dot(n, n);
    return (nLenSq > 1e-12f && isfinite(nLenSq)) ? (n * rsqrt(nLenSq)) : float3(0.0f, 0.0f, 1.0f);
}

[numthreads(64, 1, 1)]
void CSSkinRiggedVerticesMain(
    uint3 groupId       : SV_GroupID,
    uint3 groupThreadId : SV_GroupThreadID)
{
    uint jobIdx = 0u;
    uint localVertIdx = 0u;
    if ((gFlags & 4u) != 0u)
    {
        const uint subJobsPerRow = max(gMaxVertsPerJob, 1u);
        jobIdx = groupId.y * subJobsPerRow + (groupId.x >> 2u);
        localVertIdx = ((groupId.x & 3u) * 64u) + groupThreadId.x;
    }
    else
    {
        jobIdx = groupId.y;
        localVertIdx = groupId.x * 64u + groupThreadId.x;
    }

    if (jobIdx >= gJobCount)
    {
        return;
    }

    const GpuSkinJob32 job = gSkinJobs[jobIdx];
    if (localVertIdx >= job.vertexCount)
    {
        return;
    }

    const uint outVertIdx = job.outSkinnedBaseVert + localVertIdx;
    if (gTotalOutVerts > 0u && outVertIdx >= gTotalOutVerts)
    {
        return;
    }

    GpuRiggedBindVertex64 bv;
    const uint bindVertIdx = job.bindBaseVert + localVertIdx;
    [branch]
    if ((gFlags & 8u) != 0u)
    {
        const uint bOff = bindVertIdx * 40u;
        const uint4 w0 = gBindVerts.Load4(bOff + 0u);
        const uint4 w1 = gBindVerts.Load4(bOff + 16u);
        const uint2 w2 = gBindVerts.Load2(bOff + 32u);
        bv.pos = asfloat(w0.xyz);
        bv.colorPacked = w0.w;
        bv.norm = decodeOctNormalSnorm16x2(w1.x);
        bv.jointsPacked = w1.y;
        bv.uv = asfloat(w1.zw);
        bv.pad = uint2(0u, 0u);
        bv.weights = float4(
            float(w2.x & 0xFFFFu),
            float(w2.x >> 16u),
            float(w2.y & 0xFFFFu),
            float(w2.y >> 16u)) * (1.0f / 65535.0f);
    }
    else
    {
        const uint bOff = bindVertIdx * 64u;
        const uint4 w0 = gBindVerts.Load4(bOff + 0u);
        const uint4 w1 = gBindVerts.Load4(bOff + 16u);
        const uint2 w2 = gBindVerts.Load2(bOff + 32u);
        const uint4 w3 = gBindVerts.Load4(bOff + 48u);
        bv.pos = asfloat(w0.xyz);
        bv.colorPacked = w0.w;
        bv.norm = asfloat(w1.xyz);
        bv.jointsPacked = w1.w;
        bv.uv = asfloat(w2.xy);
        bv.pad = uint2(0u, 0u);
        bv.weights = asfloat(w3);
    }

    float4 w = max(bv.weights, 0.0f);
    const float wSum = w.x + w.y + w.z + w.w;
    if (wSum > 1e-6f)
    {
        w *= (1.0f / wSum);
    }
    else
    {
        w = float4(1.0f, 0.0f, 0.0f, 0.0f);
    }

    float4 cRow0 = float4(0.0f, 0.0f, 0.0f, 0.0f);
    float4 cRow1 = float4(0.0f, 0.0f, 0.0f, 0.0f);
    float4 cRow2 = float4(0.0f, 0.0f, 0.0f, 0.0f);

    [unroll]
    for (uint k = 0u; k < 4u; ++k)
    {
        const float wk = w[k];
        if (wk > 0.0f)
        {
            uint j = (bv.jointsPacked >> (k * 8u)) & 0xFFu;
            if (job.maxPaletteJoints > 0u)
            {
                j = min(j, job.maxPaletteJoints - 1u);
            }
            const uint cBase = job.currPaletteRowOffset + j * 3u;
            cRow0 += gCurrBonePalette[cBase + 0u] * wk;
            cRow1 += gCurrBonePalette[cBase + 1u] * wk;
            cRow2 += gCurrBonePalette[cBase + 2u] * wk;
        }
    }

    const float4 pos4 = float4(bv.pos, 1.0f);
    const float3 skinnedPos = float3(
        dot(pos4, cRow0),
        dot(pos4, cRow1),
        dot(pos4, cRow2));

    float3 skinnedNorm = float3(
        dot(bv.norm, cRow0.xyz),
        dot(bv.norm, cRow1.xyz),
        dot(bv.norm, cRow2.xyz));
    const float nLenSq = dot(skinnedNorm, skinnedNorm);
    skinnedNorm = (nLenSq > 1e-12f && isfinite(nLenSq))
        ? (skinnedNorm * rsqrt(nLenSq))
        : float3(0.0f, 0.0f, 1.0f);

    // Exact 36-byte D3D12NativeSceneVertex layout:
    //   0..11 : float3 position
    //  12..23 : float3 normal
    //  24..31 : float2 uv
    //  32..35 : uint   colorPacked (RGBA8)
    const uint byteOffset = outVertIdx * 36u;
    gOutSkinnedVerts36B.Store3(byteOffset + 0u,  asuint(skinnedPos));
    gOutSkinnedVerts36B.Store3(byteOffset + 12u, asuint(skinnedNorm));
    gOutSkinnedVerts36B.Store2(byteOffset + 24u, asuint(bv.uv));
    gOutSkinnedVerts36B.Store(byteOffset + 32u,  bv.colorPacked);

    const bool copyCurrToPrev = ((job.jobIdxOffset & 1u) == 0u) || ((gFlags & 2u) != 0u);
    [branch]
    if (copyCurrToPrev)
    {
        gOutPrevSkinnedPos[outVertIdx] = float4(skinnedPos, 1.0f);
    }
    else
    {
        float4 pRow0 = float4(0.0f, 0.0f, 0.0f, 0.0f);
        float4 pRow1 = float4(0.0f, 0.0f, 0.0f, 0.0f);
        float4 pRow2 = float4(0.0f, 0.0f, 0.0f, 0.0f);

        [unroll]
        for (uint kp = 0u; kp < 4u; ++kp)
        {
            const float wk = w[kp];
            if (wk > 0.0f)
            {
                uint j = (bv.jointsPacked >> (kp * 8u)) & 0xFFu;
                if (job.maxPaletteJoints > 0u)
                {
                    j = min(j, job.maxPaletteJoints - 1u);
                }
                const uint pBase = job.prevPaletteRowOffset + j * 3u;
                pRow0 += gPrevBonePalette[pBase + 0u] * wk;
                pRow1 += gPrevBonePalette[pBase + 1u] * wk;
                pRow2 += gPrevBonePalette[pBase + 2u] * wk;
            }
        }

        const float3 prevSkinnedPos = float3(
            dot(pos4, pRow0),
            dot(pos4, pRow1),
            dot(pos4, pRow2));
        gOutPrevSkinnedPos[outVertIdx] = float4(prevSkinnedPos, 1.0f);
    }
}
)";
    return kGpuSkinningComputeHlsl;
}

const char* firedodoGetDepthThinGBufferVelocityPrepassHlsl() noexcept
{
    // Motion vector convention (SV_Target0, R16G16_FLOAT):
    // Outputs pixel-space displacement (currScreenPx - prevScreenPx) =
    //   ((currClip.xy / currClip.w) - (prevClip.xy / prevClip.w)) * float2(0.5, -0.5) * viewportSizePx.
    // For NVIDIA NGX DLSS (which samples previous frame at currPx + mv * mvScale),
    // pass InMVScaleX = -1.0f, InMVScaleY = -1.0f.
    static const char* const kDepthThinGBufferVelocityPrepassHlsl = R"(
cbuffer PrepassTransformCB : register(b0)
{
    row_major float4x4 uCurrMvp;
    row_major float4x4 uPrevMvp;
    float4 uWorldRow0AndRoughness;
    float4 uWorldRow1AndMetallic;
    float4 uWorldRow2AndAlphaCutoff;
};

cbuffer PrepassUvCB : register(b1)
{
    float2 uUvScale;
    float2 uUvBias;
};

cbuffer PrepassSkinViewportCB : register(b2)
{
    uint   uUsePrevSkinnedPosBuffer;
    uint   uSkinnedBaseVert;
    float2 uViewportSizePx;
};

Texture2D<float4>        gAlbedoMaskTex  : register(t0);
StructuredBuffer<float4> gPrevSkinnedPos : register(t1);
SamplerState             sLinearWrap     : register(s0);

struct VSPrepassIn
{
    float3 position : POSITION;
    float3 normal   : NORMAL;
    float2 uv       : TEXCOORD0;
    float4 color    : COLOR0;
    uint   vertexId : SV_VertexID;
};

struct VSPrepassOut
{
    float4 positionCS : SV_Position;
    float4 currClip   : TEXCOORD0;
    float4 prevClip   : TEXCOORD1;
    float3 normalWS   : TEXCOORD2;
    float2 uv         : TEXCOORD3;
    float  vertAlpha  : TEXCOORD4;
};

struct PSPrepassMrtOut
{
    float2 velocityPx    : SV_Target0; // R16G16_FLOAT: (currScreenPx - prevScreenPx), NGX scale = (-1, -1)
    float4 thinGBuffer   : SV_Target1; // R10G10B10A2_UNORM: .rg = octahedral world normal [0..1], .b = roughness, .a = metallic
    float4 primaryAlbedo : SV_Target2; // R8G8B8A8_UNORM: .rgb = sRGB primary albedo, .a = packed material flags
};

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

VSPrepassOut VSDepthVelocityMain(VSPrepassIn input)
{
    VSPrepassOut o;
    const float4 currLocalPos4 = float4(input.position, 1.0f);
    const float4 currClip = mul(uCurrMvp, currLocalPos4);

    float3 prevLocalPos = input.position;
    if (uUsePrevSkinnedPosBuffer != 0u)
    {
        prevLocalPos = gPrevSkinnedPos[uSkinnedBaseVert + input.vertexId].xyz;
    }
    const float4 prevClip = mul(uPrevMvp, float4(prevLocalPos, 1.0f));

    o.positionCS = currClip;
    o.currClip = currClip;
    o.prevClip = prevClip;

    const float3 nWS = float3(
        dot(uWorldRow0AndRoughness.xyz, input.normal),
        dot(uWorldRow1AndMetallic.xyz, input.normal),
        dot(uWorldRow2AndAlphaCutoff.xyz, input.normal));
    o.normalWS = nWS * rsqrt(max(dot(nWS, nWS), 1e-10f));

    const float2 effUvScale = (abs(uUvScale.x) + abs(uUvScale.y) > 1e-8f)
        ? uUvScale
        : float2(1.0f, 1.0f);
    o.uv = input.uv * effUvScale + uUvBias;
    o.vertAlpha = input.color.a;
    return o;
}

PSPrepassMrtOut buildPrepassMrtOutput(VSPrepassOut input)
{
    PSPrepassMrtOut outMrt;
    float2 motionPx = float2(0.0f, 0.0f);
    if (input.currClip.w > 1e-5f && input.prevClip.w > 1e-5f)
    {
        const float2 currNdc = input.currClip.xy / input.currClip.w;
        const float2 prevNdc = input.prevClip.xy / input.prevClip.w;
        const float2 effViewport = (uViewportSizePx.x > 0.5f && uViewportSizePx.y > 0.5f)
            ? uViewportSizePx
            : float2(1920.0f, 1080.0f);
        motionPx = (currNdc - prevNdc) * float2(0.5f, -0.5f) * effViewport;
        if (any(isnan(motionPx)) || any(isinf(motionPx)))
        {
            motionPx = float2(0.0f, 0.0f);
        }
    }

    const float nLenSq = dot(input.normalWS, input.normalWS);
    const float3 unitN = (nLenSq > 1e-10f && isfinite(nLenSq))
        ? (input.normalWS * rsqrt(nLenSq))
        : float3(0.0f, 0.0f, 1.0f);
    float2 octNormal = encodeOctahedralUnorm(unitN);
    const float roughness = saturate(uWorldRow0AndRoughness.w);
    const float rawMetallic = saturate(uWorldRow1AndMetallic.w);
    const float metallic = (rawMetallic >= 0.75f) ? 1.0f : ((rawMetallic >= 0.20f) ? 0.33f : 0.0f);

    outMrt.velocityPx = motionPx;
    outMrt.thinGBuffer = float4(octNormal.x, octNormal.y, roughness, metallic);
    const uint legacyMetal2 = min(uint(rawMetallic * 3.0f + 0.5f), 3u);
    const uint legacyFlags8 = 1u | (legacyMetal2 << 6u);
    outMrt.primaryAlbedo = float4(0.46f, 0.46f, 0.46f, float(legacyFlags8) * (1.0f / 255.0f));
    return outMrt;
}

[earlydepthstencil]
PSPrepassMrtOut PSDepthThinGBufferVelocityOpaqueMain(VSPrepassOut input)
{
    return buildPrepassMrtOutput(input);
}

PSPrepassMrtOut PSDepthThinGBufferVelocityMaskMain(VSPrepassOut input)
{
    const float2 uvDx = ddx(input.uv);
    const float2 uvDy = ddy(input.uv);
    const float sampledAlpha = gAlbedoMaskTex.SampleGrad(sLinearWrap, input.uv, uvDx, uvDy).a * input.vertAlpha;
    float cutoff = (uWorldRow2AndAlphaCutoff.w > 0.0f) ? uWorldRow2AndAlphaCutoff.w : 0.5f;
    if (cutoff >= 0.02f)
    {
        uint texW = 0u, texH = 0u;
        gAlbedoMaskTex.GetDimensions(texW, texH);
        const float2 texDims = float2((texW > 0u) ? float(texW) : 512.0f, (texH > 0u) ? float(texH) : 512.0f);
        const float2 dxTex = uvDx * texDims;
        const float2 dyTex = uvDy * texDims;
        const float estMip = 0.5f * log2(max(max(dot(dxTex, dxTex), dot(dyTex, dyTex)), 1e-8f));
        const float mipRelax = saturate((estMip - 1.0f) * 0.30f);
        const float distRelax = saturate((max(input.currClip.w, 0.0f) - 28.0f) * 0.015f) * 0.65f;
        const float relaxT = max(mipRelax, distRelax);
        cutoff = lerp(cutoff, min(cutoff, max(0.32f, cutoff * 0.65f)), relaxT);
    }
    clip(sampledAlpha - cutoff);
    return buildPrepassMrtOutput(input);
}
)";
    return kDepthThinGBufferVelocityPrepassHlsl;
}

const char* firedodoGetHiZPyramidAndPredicationComputeHlsl() noexcept
{
    static const char* const kHiZPyramidAndPredicationComputeHlsl = R"(
cbuffer HiZCB : register(b0)
{
    uint2 srcDim;
    uint2 dstDim;
    uint  reverseZ;
    uint3 pad;
};

Texture2D<float>   gSrcDepth    : register(t0);
RWTexture2D<float> gDstHiZMip0  : register(u0);

[numthreads(8, 8, 1)]
void CSBuildHiZMip0Main(uint3 dtid : SV_DispatchThreadID)
{
    uint2 sDim = srcDim;
    uint2 dDim = dstDim;
    if (sDim.x == 0u || sDim.y == 0u)
    {
        gSrcDepth.GetDimensions(sDim.x, sDim.y);
    }
    if (dDim.x == 0u || dDim.y == 0u)
    {
        gDstHiZMip0.GetDimensions(dDim.x, dDim.y);
    }
    if (dtid.x >= dDim.x || dtid.y >= dDim.y || sDim.x == 0u || sDim.y == 0u)
    {
        return;
    }
    const int2 loadPos = int2(min(dtid.xy, sDim - uint2(1u, 1u)));
    gDstHiZMip0[dtid.xy] = gSrcDepth.Load(int3(loadPos, 0));
}

[numthreads(8, 8, 1)]
void CSDownsampleHiZMipMain(uint3 dtid : SV_DispatchThreadID)
{
    uint2 sDim = srcDim;
    uint2 dDim = dstDim;
    if (sDim.x == 0u || sDim.y == 0u)
    {
        gSrcDepth.GetDimensions(sDim.x, sDim.y);
    }
    if (dDim.x == 0u || dDim.y == 0u)
    {
        gDstHiZMip0.GetDimensions(dDim.x, dDim.y);
    }
    if (dtid.x >= dDim.x || dtid.y >= dDim.y || sDim.x == 0u || sDim.y == 0u)
    {
        return;
    }

    const uint2 maxSrc = sDim - uint2(1u, 1u);
    const uint2 base = dtid.xy * 2u;
    const uint tapsX = ((sDim.x & 1u) != 0u) ? 3u : 2u;
    const uint tapsY = ((sDim.y & 1u) != 0u) ? 3u : 2u;

    float farthest = (reverseZ != 0u) ? 1.0f : 0.0f;
    [loop]
    for (uint dy = 0u; dy < tapsY; ++dy)
    {
        const int sy = int(min(base.y + dy, maxSrc.y));
        [loop]
        for (uint dx = 0u; dx < tapsX; ++dx)
        {
            const int sx = int(min(base.x + dx, maxSrc.x));
            const float d = gSrcDepth.Load(int3(sx, sy, 0));
            farthest = (reverseZ != 0u) ? min(farthest, d) : max(farthest, d);
        }
    }
    gDstHiZMip0[dtid.xy] = farthest;
}

cbuffer HiZCullCB : register(b0)
{
    float4 vpVec[4];
    uint2  hiZMip0Dim;
    uint   mipCount;
    uint   drawCount;
    uint   reverseZCull;
    float  nearZ;
    uint2  cullPad;
};

struct GpuCullAabb32
{
    float3 minWorld;
    uint   flags;
    float3 maxWorld;
    uint   pad;
};

StructuredBuffer<GpuCullAabb32> gDrawAabbs      : register(t0);
Texture2D<float>                gHiZPyramid     : register(t1);
RWByteAddressBuffer             gPredicationOut : register(u0);

[numthreads(64, 1, 1)]
void CSCullHiZPredicationMain(uint3 dtid : SV_DispatchThreadID)
{
    const uint idx = dtid.x;
    if (idx >= drawCount)
    {
        return;
    }

    const GpuCullAabb32 aabb = gDrawAabbs[idx];
    if (aabb.flags == 0u ||
        any(aabb.minWorld > aabb.maxWorld) ||
        mipCount == 0u ||
        hiZMip0Dim.x == 0u ||
        hiZMip0Dim.y == 0u)
    {
        gPredicationOut.Store2(idx * 8u, uint2(0u, 0u));
        return;
    }

    // Support both Firedodo row-major ViewProj (row3.xyz == unit camera forward)
    // and column-packed ViewProj (col3 of rows 0..2 == unit camera forward).
    const float row3LenSq = dot(vpVec[3].xyz, vpVec[3].xyz);
    const float3 wVec = float3(vpVec[0].w, vpVec[1].w, vpVec[2].w);
    const float colWLenSq = dot(wVec, wVec);
    const bool colPacked = (abs(colWLenSq - 1.0f) < 1e-2f) && (abs(row3LenSq - 1.0f) >= 1e-2f);

    const float effNearZ = max(nearZ, 1e-4f);
    float2 minUv = float2(1e9f, 1e9f);
    float2 maxUv = float2(-1e9f, -1e9f);
    float aabbClosestDepth = (reverseZCull != 0u) ? 0.0f : 1.0f;

    [unroll]
    for (uint ci = 0u; ci < 8u; ++ci)
    {
        const float3 corner = float3(
            ((ci & 1u) != 0u) ? aabb.maxWorld.x : aabb.minWorld.x,
            ((ci & 2u) != 0u) ? aabb.maxWorld.y : aabb.minWorld.y,
            ((ci & 4u) != 0u) ? aabb.maxWorld.z : aabb.minWorld.z);
        const float4 p4 = float4(corner, 1.0f);
        const float4 clip = colPacked
            ? (corner.x * vpVec[0] + corner.y * vpVec[1] + corner.z * vpVec[2] + vpVec[3])
            : float4(dot(vpVec[0], p4), dot(vpVec[1], p4), dot(vpVec[2], p4), dot(vpVec[3], p4));

        if (clip.w <= effNearZ)
        {
            gPredicationOut.Store2(idx * 8u, uint2(0u, 0u));
            return;
        }

        const float invW = 1.0f / clip.w;
        const float2 ndc = clip.xy * invW;
        const float ndcZ = saturate(clip.z * invW);
        const float2 uv = float2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f);

        minUv = min(minUv, uv);
        maxUv = max(maxUv, uv);
        aabbClosestDepth = (reverseZCull != 0u)
            ? max(aabbClosestDepth, ndcZ)
            : min(aabbClosestDepth, ndcZ);
    }

    if (maxUv.x <= 0.0f || minUv.x >= 1.0f || maxUv.y <= 0.0f || minUv.y >= 1.0f)
    {
        gPredicationOut.Store2(idx * 8u, uint2(0u, 0u));
        return;
    }

    const float2 clampedMinUv = saturate(minUv);
    const float2 clampedMaxUv = saturate(maxUv);
    const float2 uvSpan = clampedMaxUv - clampedMinUv;
    if ((uvSpan.x * uvSpan.y) > 0.50f)
    {
        gPredicationOut.Store2(idx * 8u, uint2(0u, 0u));
        return;
    }

    const float2 mip0SizeF = float2(hiZMip0Dim);
    const float2 bboxSizePx = uvSpan * mip0SizeF;
    const float maxSidePx = max(max(bboxSizePx.x, bboxSizePx.y), 1.0f);
    const uint maxMip = mipCount - 1u;
    uint mip = min((uint)max(0.0f, ceil(log2(maxSidePx))), maxMip);

    uint mipW = 1u, mipH = 1u, numLevels = 1u;
    gHiZPyramid.GetDimensions(mip, mipW, mipH, numLevels);
    mipW = max(mipW, 1u);
    mipH = max(mipH, 1u);

    const uint2 minPx0 = uint2(clamp(int2(floor(clampedMinUv * mip0SizeF)), int2(0, 0), int2(hiZMip0Dim) - int2(1, 1)));
    const uint2 maxPx0 = uint2(clamp(int2(floor(min(clampedMaxUv * mip0SizeF, mip0SizeF - 1e-4f))), int2(0, 0), int2(hiZMip0Dim) - int2(1, 1)));

    const int2 maxMipCoord = int2(int(mipW) - 1, int(mipH) - 1);
    const int2 uvMinT = clamp(int2(floor(clampedMinUv * float2(mipW, mipH))), int2(0, 0), maxMipCoord);
    const int2 uvMaxT = clamp(int2(floor(min(clampedMaxUv * float2(mipW, mipH), float2(mipW, mipH) - 1e-4f))), int2(0, 0), maxMipCoord);
    const int2 shiftMinT = clamp(int2(minPx0 >> mip), int2(0, 0), maxMipCoord);
    const int2 shiftMaxT = clamp(int2(maxPx0 >> mip), int2(0, 0), maxMipCoord);

    const int2 tMin = min(uvMinT, shiftMinT);
    const int2 tMax = max(uvMaxT, shiftMaxT);
    if ((tMax.x - tMin.x) > 2 || (tMax.y - tMin.y) > 2)
    {
        gPredicationOut.Store2(idx * 8u, uint2(0u, 0u));
        return;
    }

    float hiZFarthestDepth = (reverseZCull != 0u) ? 1.0f : 0.0f;
    [loop]
    for (int ty = tMin.y; ty <= tMax.y; ++ty)
    {
        [loop]
        for (int tx = tMin.x; tx <= tMax.x; ++tx)
        {
            const float hz = gHiZPyramid.Load(int3(tx, ty, int(mip)));
            hiZFarthestDepth = (reverseZCull != 0u)
                ? min(hiZFarthestDepth, hz)
                : max(hiZFarthestDepth, hz);
        }
    }

    bool occluded = false;
    if (reverseZCull != 0u)
    {
        occluded = (hiZFarthestDepth > 1e-6f) && (aabbClosestDepth < (hiZFarthestDepth - 1e-5f));
    }
    else
    {
        occluded = (hiZFarthestDepth < 0.999999f) && (aabbClosestDepth > (hiZFarthestDepth + 1e-5f));
    }

    // D3D12_PREDICATION_OP_NOT_EQUAL_ZERO: 0 = execute draw, 1 = skip occluded draw.
    gPredicationOut.Store2(idx * 8u, uint2(occluded ? 1u : 0u, 0u));
}
)";
    return kHiZPyramidAndPredicationComputeHlsl;
}

const char* firedodoGetBindlessPrepassHlsl() noexcept
{
    static const std::string kBindlessPrepassHlsl = std::string(R"(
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

struct VSPrepassBindlessIn
{
    float3 position   : POSITION;
    float3 normal     : NORMAL;
    float2 uv         : TEXCOORD0;
    float4 color      : COLOR0;
    uint   vertexId   : SV_VertexID;
    uint   instanceId : SV_InstanceID;
};

struct VSPrepassBindlessOut
{
    float4 positionCS  : SV_Position;
    float4 currClip    : TEXCOORD0;
    float4 prevClip    : TEXCOORD1;
    float3 normalWS    : TEXCOORD2;
    float2 uv          : TEXCOORD3;
    float4 vertColor   : TEXCOORD4;
    float3 worldCamRel : TEXCOORD5;
    nointerpolation uint drawPktIdx : TEXCOORD6;
};

struct PSPrepassMrtOut
{
    float2 velocityPx    : SV_Target0; // R16G16_FLOAT: (currScreenPx - prevScreenPx), NGX scale = (-1, -1)
    float4 thinGBuffer   : SV_Target1; // R10G10B10A2_UNORM: .rg = octahedral world normal [0..1], .b = roughness, .a = metallic
    float4 primaryAlbedo : SV_Target2; // R8G8B8A8_UNORM: .rgb = sRGB primary albedo, .a = packed flags
};

bool isMainReverseZActive()
{
#ifdef FIREDODO_NATIVE_MAIN_REVERSE_Z
    return true;
#else
    return (uPassModeAndFlags & 256u) != 0u;
#endif
}

bool usesAuthoredPbrMask(uint matFlags)
{
#ifdef FIREDODO_PBR_AUTHORED_MASK
    const bool enabled = true;
#else
    const bool enabled = ((uPassModeAndFlags & 512u) != 0u);
#endif
    return enabled && ((matFlags & 65536u) != 0u);
}

void bindlessResolvePrepassFlagsAndLitCutoff(
    FiredodoGpuDrawPacket pkt,
    out uint outMatFlags,
    out float outLitCutoff)
{
    const uint passMode = (uPassModeAndFlags & 0xFFu);
    const uint lowMetaFlags = (pkt.metaPacked.y & 0x007FFFFFu);
    const uint rawFlags = (lowMetaFlags != 0u)
        ? lowMetaFlags
        : (((uint)(pkt.texCoordScaleBias.w + 0.5f)) & 0x007FFFFFu);
    if (passMode == 5u)
    {
        outLitCutoff = 0.97f;
        outMatFlags = (rawFlags | 256u) & ~512u;
    }
    else if (passMode == 6u)
    {
        outLitCutoff = 0.004f;
        outMatFlags = (rawFlags | 256u | 512u);
    }
    else
    {
        outLitCutoff = pkt.texCoordScaleBias.z;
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
)") + std::string(R"(
VSPrepassBindlessOut VSDepthVelocityBindlessMain(VSPrepassBindlessIn input)
{
    VSPrepassBindlessOut o;
    uint drawPktIdx = uDrawPacketIndex + input.instanceId;
    const bool isProxyMergedMat = ((gDrawPackets[drawPktIdx].metaPacked.w & 0x80000000u) != 0u);
    if (isProxyMergedMat)
    {
        const uint matOff =
            (uint)(input.color.r * 255.0f + 0.5f) |
            ((uint)(input.color.g * 255.0f + 0.5f) << 8u);
        drawPktIdx = uDrawPacketIndex + matOff;
    }
    o.drawPktIdx = drawPktIdx;
    const FiredodoGpuDrawPacket pkt = gDrawPackets[drawPktIdx];
    uint matFlags = 0u;
    float litCutoff = 0.0f;
    bindlessResolvePrepassFlagsAndLitCutoff(pkt, matFlags, litCutoff);

    // Bit-for-bit depth invariance with VSLitMeshMain (Zero-Write Opaque Lit PSOs).
    precise float4 localPos4 = float4(input.position, 1.0f);
    precise float3 worldPos = firedodoWorldPosCamRel(pkt, localPos4);
    precise float4 basePosCS = mul(uUnjitteredViewProj, float4(worldPos, 1.0f));

    o.positionCS = applyBindlessClipDepthBias(basePosCS, matFlags, litCutoff, isMainReverseZActive());
    o.currClip = basePosCS;
    o.worldCamRel = worldPos;

    const uint arenaMode = (pkt.metaPacked.z >> 30u);
    const uint skinnedBaseVert = (pkt.metaPacked.z & 0x1FFFFFFFu);
    float3 prevLocalPos = input.position;
    if (arenaMode == 2u)
    {
        prevLocalPos = gPrevSkinnedPos[skinnedBaseVert + input.vertexId].xyz;
    }
    const float4 prevLocalPos4 = float4(prevLocalPos, 1.0f);
    float4 prevR0 = pkt.prevWorldRow0;
    float4 prevR1 = pkt.prevWorldRow1;
    float4 prevR2 = pkt.prevWorldRow2;
    if ((uPassModeAndFlags & 524288u) != 0u)
    {
        prevR0.w -= uFrameCameraOriginAndTime.x;
        prevR1.w -= uFrameCameraOriginAndTime.y;
        prevR2.w -= uFrameCameraOriginAndTime.z;
    }
    const float3 prevWorldCamRel = float3(
        dot(prevR0, prevLocalPos4),
        dot(prevR1, prevLocalPos4),
        dot(prevR2, prevLocalPos4));
    o.prevClip = mul(uPrevViewProjForCurrCamRel, float4(prevWorldCamRel, 1.0f));

    if ((matFlags & 0x00300000u) != 0u)
    {
        o.normalWS = float3(0.0f, 0.0f, 1.0f);
    }
    else
    {
        const float3 nWS = float3(
            dot(pkt.worldRow0.xyz, input.normal),
            dot(pkt.worldRow1.xyz, input.normal),
            dot(pkt.worldRow2.xyz, input.normal));
        o.normalWS = nWS * rsqrt(max(dot(nWS, nWS), 1e-10f));
    }

    const float2 animUv = firedodoApplyDrawTexMatrix2x3(pkt, input.uv);
    if ((matFlags & 2048u) != 0u)
    {
        const float2 effUvScale = (abs(pkt.texCoordScaleBias.x) + abs(pkt.texCoordScaleBias.y) > 1e-8f)
            ? pkt.texCoordScaleBias.xy
            : float2(1.0f, 1.0f);
        o.uv = animUv * effUvScale;
    }
    else
    {
        o.uv = animUv;
    }
    o.vertColor = isProxyMergedMat ? float4(1.0f, 1.0f, 1.0f, 1.0f) : input.color;
    return o;
}

VSPrepassBindlessOut VSDepthVelocityMain(VSPrepassBindlessIn input)
{
    return VSDepthVelocityBindlessMain(input);
}

struct PrepassRoleUvTransform { float3 rowU; float3 rowV; };

float2 applyPrepassRoleUv(PrepassRoleUvTransform transform, float2 uv)
{
    const float3 inp = float3(uv, 1.0f);
    return float2(dot(transform.rowU, inp), dot(transform.rowV, inp));
}

PrepassRoleUvTransform firedodoLoadPrepassRoleUvTransform(uint idx)
{
    const uint loSlot = (uGlobalSrvSlots.w & 0xFFFFu);
    const uint slot = (loSlot != 0u) ? min(loSlot, 32767u) : 8204u;
    StructuredBuffer<PrepassRoleUvTransform> roleBuf = ResourceDescriptorHeap[uSrvHeapFrameBase + slot];
    return roleBuf[idx];
}

struct PrepassTerrainRegionMaterial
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

float prepassSrgbToLinearChannel(float c)
{
    return (c <= 0.04045f) ? (c * (1.0f / 12.92f)) : pow(max((c + 0.055f) * (1.0f / 1.055f), 0.0f), 2.4f);
}

float3 prepassSrgbToLinearRgb(float3 c)
{
    return float3(
        prepassSrgbToLinearChannel(saturate(c.r)),
        prepassSrgbToLinearChannel(saturate(c.g)),
        prepassSrgbToLinearChannel(saturate(c.b)));
}

float prepassLinearToSrgbChannel(float c)
{
    c = saturate(c);
    return (c <= 0.0031308f) ? (c * 12.92f) : (1.055f * pow(c, 1.0f / 2.4f) - 0.055f);
}

float3 prepassLinearToSrgbRgb(float3 c)
{
    return float3(
        prepassLinearToSrgbChannel(c.r),
        prepassLinearToSrgbChannel(c.g),
        prepassLinearToSrgbChannel(c.b));
}
)") + std::string(R"(
// Wildfire R158: Orient smooth interpolated normals without flipping curved front-facing PBR
// silhouettes 180 deg into solid geometry (which caused XeGTAO=0 + DXR self-hit black outlines).
float3 firedodoOrientPrepassNormal(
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
// Weather Phase 3 (ThinGBuffer + PrimaryAlbedo): Match PBR wetness, puddles, raindrop ripples,
// snow cover, roof shelter PCF (SRV 8252u), coastal wet wake, and avatar masking identically
// so DXR reflections, SSR, SSGI, and DLSS Ray Reconstruction guides stay 100% coherent.
float firedodoPrepassWeatherHash21(float2 p)
{
    float3 p3 = frac(float3(p.xyx) * 0.1031f);
    p3 += dot(p3, p3.yzx + 33.33f);
    return frac((p3.x + p3.y) * p3.z);
}

float firedodoPrepassWeatherNoise2D(float2 p)
{
    const float2 i = floor(p);
    const float2 f = frac(p);
    const float2 u = f * f * (3.0f - 2.0f * f);
    const float a = firedodoPrepassWeatherHash21(i);
    const float b = firedodoPrepassWeatherHash21(i + float2(1.0f, 0.0f));
    const float c = firedodoPrepassWeatherHash21(i + float2(0.0f, 1.0f));
    const float d = firedodoPrepassWeatherHash21(i + float2(1.0f, 1.0f));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float2 firedodoPrepassSurfRainRipples(float2 worldXY, float timeSec, float strength)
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
        const float h0 = firedodoPrepassWeatherHash21(cell);
        const float h1 = firedodoPrepassWeatherHash21(cell + float2(37.1f, 17.3f));
        const float h2 = firedodoPrepassWeatherHash21(cell + float2(91.7f, 53.9f));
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

float firedodoPrepassEvalShelterExposure(float3 worldPos)
{
    const uint surfFlags = uint(uWeatherSurfaceParams.w + 0.5f);
    if ((surfFlags & 1u) == 0u || uWeatherShelterBounds.w <= 1.0f)
    {
        return 1.0f;
    }
    if (worldPos.z >= uWeatherShelterBounds.z)
    {
        return 1.0f;
    }
    const float2 driftN = float2(
        firedodoPrepassWeatherNoise2D(worldPos.xy * 1.45f + float2(7.3f, 2.1f)) - 0.5f,
        firedodoPrepassWeatherNoise2D(worldPos.xy * 1.45f + float2(-4.1f, 11.7f)) - 0.5f);
    const float2 jitteredXY = worldPos.xy + driftN * 0.22f;
    const float2 sUv = float2(
        (jitteredXY.x - uWeatherShelterBounds.x) * (1.0f / 64.0f) + 0.5f,
        0.5f - (jitteredXY.y - uWeatherShelterBounds.y) * (1.0f / 64.0f));
    if (sUv.x <= 0.01f || sUv.x >= 0.99f || sUv.y <= 0.01f || sUv.y >= 0.99f)
    {
        return 1.0f;
    }
    Texture2D<float> shelterTex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8252u];
    SamplerComparisonState sShelterCmp = SamplerDescriptorHeap[(uPassAux & 0x30u) + 6u];
    const float invRange = rcp(max(uWeatherShelterBounds.w, 1.0f));
    const float refD = clamp((uWeatherShelterBounds.z - (worldPos.z + 0.35f)) * invRange, 0.0f, 0.9995f);
    const float2 radUv = float2(2.65f / 512.0f, 2.65f / 512.0f);
    const float rotA = firedodoPrepassWeatherNoise2D(worldPos.xy * 0.65f) * 6.2831853f;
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
}
)") + std::string(R"(
void firedodoPrepassApplyWeatherSurface(
    float3 worldPos,
    float camDist,
    bool isRiggedAvatar,
    float metallic,
    inout float3 ioLinAlbedo,
    inout float ioRoughness,
    inout float3 ioN)
{
    const uint surfFlags = uint(uWeatherSurfaceParams.w + 0.5f);
    if (isRiggedAvatar && (surfFlags & 4u) == 0u)
    {
        return;
    }
    const float shelterExp = firedodoPrepassEvalShelterExposure(worldPos);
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
            ioLinAlbedo *= lerp(1.0f, 0.68f, avWet * (1.0f - metallic) * saturate(ioRoughness * 1.15f + 0.15f));
            ioRoughness = lerp(ioRoughness, max(0.11f, ioRoughness * 0.36f), avWet * 0.92f);
            const float avRainRate = saturate(uWeatherSurfaceParams.z) * frontActiveRain * shelterExp;
            if (avRainRate > 0.02f && camDist < 22.0f && abs(ioN.z) < 0.88f)
            {
                const float beadFade = saturate(1.0f - camDist * (1.0f / 22.0f)) * avRainRate * avWet;
                const float2 streakCoord = float2((worldPos.x + worldPos.y) * 14.0f, worldPos.z * 5.5f + uWeatherWaterAndWaveParams.w * 2.2f);
                const float beadN = firedodoPrepassWeatherNoise2D(streakCoord) - 0.5f;
                const float beadSlope = beadN * beadFade * 0.065f;
                ioN = normalize(ioN + float3(beadSlope, -beadSlope * 0.7f, beadSlope * 0.4f));
            }
        }
        else
        {
            const float upBias = smoothstep(-0.15f, 0.30f, ioN.z) * lerp(0.58f, 1.0f, saturate(ioN.z));
            const float surfWet = rawWet * upBias;
            const float porousDark = lerp(1.0f, 0.46f, surfWet * (1.0f - metallic) * saturate(ioRoughness * 1.45f));
            ioLinAlbedo *= porousDark;
            ioRoughness = lerp(ioRoughness, max(0.06f, ioRoughness * 0.24f), surfWet);

            if (ioN.z > 0.72f && surfWet > 0.15f)
            {
                const float puddleN = 0.65f * firedodoPrepassWeatherNoise2D(worldPos.xy * 0.14f) +
                                      0.35f * firedodoPrepassWeatherNoise2D(worldPos.xy * 0.42f);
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
                    const float2 ripSlope = firedodoPrepassSurfRainRipples(worldPos.xy, uWeatherWaterAndWaveParams.w, ripWeight);
                    ioN = normalize(ioN + float3(ripSlope.x, ripSlope.y, 0.0f));
                }
            }
        }
    }

    const float rawSnow = saturate(uWeatherSurfaceParams.y) * shelterExp * frontWake;
    if (rawSnow > 0.004f)
    {
        const float3 snowCol = float3(0.76f, 0.80f, 0.86f);
        if (isRiggedAvatar)
        {
            const float2 avCoord = worldPos.xy * 1.45f + float2(worldPos.z * 0.90f, -worldPos.z * 0.70f);
            const float avSnowN = 0.62f * firedodoPrepassWeatherNoise2D(avCoord) +
                                  0.38f * firedodoPrepassWeatherNoise2D(avCoord * 2.6f + float2(4.3f, -2.7f));
            const float avAngleThresh = lerp(0.66f, 0.36f, rawSnow);
            const float avSnowMask = saturate(((ioN.z - avAngleThresh) * 3.1f + (avSnowN - 0.5f) * 0.44f) *
                                              smoothstep(0.03f, 0.32f, rawSnow));
            const float avSnow = avSnowMask * rawSnow * 0.72f;
            if (avSnow > 0.004f)
            {
                ioLinAlbedo = lerp(ioLinAlbedo, snowCol, avSnow);
                ioN = normalize(lerp(ioN, float3(0.0f, 0.0f, 1.0f), avSnow * 0.25f));
                const float avGlintDist = saturate(1.0f - camDist * (1.0f / 16.0f));
                const float avGlint = step(0.955f, firedodoPrepassWeatherHash21(floor(avCoord * 16.0f))) * avGlintDist;
                ioRoughness = lerp(ioRoughness, lerp(0.58f, 0.20f, avGlint), avSnow);
            }
        }
        else
        {
            const float snowNoise = 0.65f * firedodoPrepassWeatherNoise2D(worldPos.xy * 0.18f + float2(3.7f, -1.9f)) +
                                    0.35f * firedodoPrepassWeatherNoise2D(worldPos.xy * 0.85f);
            const float angleThresh = lerp(0.72f, 0.28f, rawSnow);
            const float snowFactor = saturate(((ioN.z - angleThresh) * 3.4f + (snowNoise - 0.5f) * 0.55f) *
                                              smoothstep(0.02f, 0.35f, rawSnow)) * rawSnow;
            if (snowFactor > 0.004f)
            {
                ioLinAlbedo = lerp(ioLinAlbedo, snowCol, snowFactor);
                ioN = normalize(lerp(ioN, float3(0.0f, 0.0f, 1.0f), snowFactor * 0.45f));
                const float glintDist = saturate(1.0f - camDist * (1.0f / 24.0f));
                const float glint = step(0.965f, firedodoPrepassWeatherHash21(floor(worldPos.xy * 18.0f))) * glintDist;
                ioRoughness = lerp(ioRoughness, lerp(0.54f, 0.16f, glint), snowFactor);
            }
        }
    }
}
)") + std::string(R"(

PSPrepassMrtOut buildBindlessPrepassMrtOutput(
    VSPrepassBindlessOut input,
    FiredodoGpuDrawPacket pkt,
    uint matFlags,
    bool hasPreSampledAlbedo,
    float3 preSampledAlbedoRgb,
    bool isFrontFace)
{
    PSPrepassMrtOut outMrt;
    const float2 uvDx = ddx(input.uv);
    const float2 uvDy = ddy(input.uv);
    const float3 dPosDx = ddx(input.worldCamRel);
    const float3 dPosDy = ddy(input.worldCamRel);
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

    const float nLenSq = dot(input.normalWS, input.normalWS);
    float3 unitN = (nLenSq > 1e-10f && isfinite(nLenSq))
        ? (input.normalWS * rsqrt(nLenSq))
        : float3(0.0f, 0.0f, 1.0f);
    // R79c + Wildfire R158: Flip true backfaces and inverted normals, but project front-facing curved
    // grazing silhouettes into the front view hemisphere instead of negating 180 deg into solid meshes.
    {
        const float camDistSqPre = dot(input.worldCamRel, input.worldCamRel);
        const float3 preV = -input.worldCamRel * rsqrt(max(camDistSqPre, 1e-8f));
        const float worldDet = dot(cross(pkt.worldRow0.xyz, pkt.worldRow1.xyz), pkt.worldRow2.xyz);
        const bool mirrorPassFlipped = ((uPassModeAndFlags & 262144u) != 0u);
        unitN = firedodoOrientPrepassNormal(
            unitN,
            preV,
            dPosDx,
            dPosDy,
            mirrorPassFlipped ? !isFrontFace : isFrontFace,
            worldDet,
            0.04f);
    }
    float2 octNormal = encodeOctahedralUnorm(unitN);

    const bool isUnlitFullbright = (matFlags & 0x00300000u) != 0u;
    const bool isTerrainMat = (matFlags & 2048u) != 0u;
    const bool isPlanarMirrorRecv = ((matFlags & 0x00400000u) != 0u) && ((matFlags & 128u) == 0u) && !isTerrainMat;
    const bool hasPlanarPlane = ((uPassModeAndFlags & 262144u) == 0u) &&
        (dot(uPlanarMirrorPlaneAndActive.xyz, uPlanarMirrorPlaneAndActive.xyz) > 0.5f);
    const float3 preGeomN = unitN;
    const float mPlaneDist = hasPlanarPlane
        ? abs(dot(uPlanarMirrorPlaneAndActive.xyz, input.worldCamRel) + uPlanarMirrorPlaneAndActive.w)
        : 0.0f;
    const float mPlaneAlign = hasPlanarPlane
        ? dot(preGeomN, normalize(uPlanarMirrorPlaneAndActive.xyz))
        : 1.0f;
    // Paket 5: When DXR reflections are active (bit 30), trust per-draw kMatFlagPlanarMirrorReceiver
    // directly across all visible mirrors instead of rejecting non-winning mirrors via single-plane distance/alignment.
    const bool dxrMirrorsActive = ((uPunctualAndWaveBCounts.w & 1073741824u) != 0u);
    const bool explicitMirrorFrag = isPlanarMirrorRecv && ((uPassModeAndFlags & 262144u) == 0u) &&
        (dxrMirrorsActive || !hasPlanarPlane || ((mPlaneDist <= 0.48f) && (mPlaneAlign > 0.65f)));
    const bool isGltfPbr = (matFlags & 32u) != 0u;

    // Wildfire R153 (PT Steg 1A): Resolve primary linear base albedo once during prepass (reusing any
    // masked-pass albedo fetch and avoiding double-sampling on mirrors) so DXR skips primary TLAS rays.
    float3 primaryLinAlbedo = float3(0.18f, 0.18f, 0.18f);
    float3 rawBaseTexSrgb = float3(1.0f, 1.0f, 1.0f);
    bool resolvedTerrainAlbedo = false;
    bool resolvedTerrainMat = false;
    bool resolvedTerrainIsPbr = false;
    float resolvedTerrainRoughness = 0.88f;
    float resolvedTerrainMetallic = 0.0f;
    if (isTerrainMat)
    {
        const uint terrRegionCount = min(uPunctualAndWaveBCounts.y, 32u);
        const uint regionIdx = (pkt.metaPacked.x >> 3u) & 31u;
        if (regionIdx < terrRegionCount)
        {
            StructuredBuffer<PrepassTerrainRegionMaterial> gTerrRegs = ResourceDescriptorHeap[uSrvHeapFrameBase + 8213u];
            const PrepassTerrainRegionMaterial reg = gTerrRegs[regionIdx];
            if (reg.regionParams.z > 0.5f)
            {
                const float4 posW = max(input.vertColor, 0.0f);
                const float wTot = dot(posW, float4(1.0f, 1.0f, 1.0f, 1.0f));
                const float4 weights = (wTot > 1e-4f) ? (posW / wTot) : float4(1.0f, 0.0f, 0.0f, 0.0f);
                const float2 dWorldXYDx = ddx(input.worldCamRel.xy);
                const float2 dWorldXYDy = ddy(input.worldCamRel.xy);
                const float2 regionLocalXY = (input.worldCamRel.xy + uFrameCameraOriginAndTime.xy) - reg.regionParams.xy;
                SamplerState terrSamp = SamplerDescriptorHeap[NonUniformResourceIndex((uPassAux & 0x30u) + (pkt.metaPacked.x & 7u))];
                float3 linSum = float3(0.0f, 0.0f, 0.0f);
                float roughSum = 0.0f;
                float metalSum = 0.0f;
                float activeW = 0.0f;
                [unroll]
                for (uint li = 0u; li < 4u; ++li)
                {
                    const float w = weights[li];
                    if (w > 0.004f)
                    {
                        const uint albSlot = min(reg.albedoSrvSlots[li], 32767u);
                        const uint ormSlot = min(reg.ormSrvSlots[li], 32767u);
                        const uint lFlags = reg.layerFlags[li];
                        const float4 uvSO = reg.uvScaleOffset[li];
                        const float3 bcf = max(reg.baseColorFactor[li].rgb, 0.0f);
                        const bool layerPbr = ((lFlags & 1u) != 0u);
                        const float2 lUv = regionLocalXY * uvSO.xy + uvSO.zw;
                        const float2 dLUvDx = dWorldXYDx * uvSO.xy;
                        const float2 dLUvDy = dWorldXYDy * uvSO.xy;
                        Texture2D<float4> lTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + ((albSlot != 0u) ? albSlot : 1u))];
                        const float3 lRgb = lTex.SampleGrad(terrSamp, lUv, dLUvDx, dLUvDy).rgb;
                        const float3 lLin = prepassSrgbToLinearRgb(lRgb) * (layerPbr ? bcf : prepassSrgbToLinearRgb(saturate(bcf)));
                        float layerRough = clamp(reg.roughnessFactors[li], 0.04f, 1.0f);
                        float layerMetal = layerPbr ? saturate(reg.metallicFactors[li]) : 0.0f;
                        if ((lFlags & 4u) != 0u && ormSlot > 0u)
                        {
                            Texture2D<float4> ormTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + ormSlot)];
                            const float4 ormSample = ormTex.SampleGrad(terrSamp, lUv, dLUvDx, dLUvDy);
                            layerRough = clamp(layerRough * ormSample.g, 0.04f, 1.0f);
                            layerMetal = layerPbr ? saturate(layerMetal * ormSample.b) : 0.0f;
                        }
                        linSum += lLin * w;
                        roughSum += layerRough * w;
                        metalSum += layerMetal * w;
                        activeW += w;
                    }
                }
                if (activeW > 1e-4f)
                {
                    const float invW = 1.0f / activeW;
                    primaryLinAlbedo = saturate(linSum * invW);
                    resolvedTerrainRoughness = clamp(roughSum * invW, 0.04f, 1.0f);
                    resolvedTerrainMetallic = saturate(metalSum * invW);
                    resolvedTerrainIsPbr = (reg.regionParams.w > 0.5f);
                    resolvedTerrainAlbedo = true;
                    resolvedTerrainMat = true;
                }
            }
        }
    }
    if (!resolvedTerrainAlbedo)
    {
        if (hasPreSampledAlbedo)
        {
            rawBaseTexSrgb = saturate(preSampledAlbedoRgb);
        }
        else if (pkt.srvHeapIndices.x != 0u)
        {
            Texture2D<float4> baseTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(pkt.srvHeapIndices.x, 32767u))];
            SamplerState baseSamp = SamplerDescriptorHeap[NonUniformResourceIndex((uPassAux & 0x30u) + (pkt.metaPacked.x & 7u))];
            rawBaseTexSrgb = saturate(baseTex.SampleGrad(baseSamp, input.uv, uvDx, uvDy).rgb);
        }
        const float3 vcRgb = max(input.vertColor.rgb, 0.0f);
        const float3 bcfRgb = max(pkt.baseColorFactor.rgb, 0.0f);
        primaryLinAlbedo = isGltfPbr
            ? saturate(prepassSrgbToLinearRgb(rawBaseTexSrgb) * vcRgb * bcfRgb)
            : saturate(prepassSrgbToLinearRgb(saturate(rawBaseTexSrgb * vcRgb * bcfRgb)));
    }
)") + std::string(R"(
    float roughness = 1.0f;
    float metallic = 0.0f;
    float rawPbrMetallic = 0.0f;
    bool encodeMirrorHint = false;
    if (!isUnlitFullbright)
    {
        if (resolvedTerrainMat)
        {
            roughness = resolvedTerrainRoughness;
            rawPbrMetallic = resolvedTerrainIsPbr ? resolvedTerrainMetallic : 0.0f;
            metallic = (resolvedTerrainMetallic >= 0.75f) ? 1.0f : ((resolvedTerrainMetallic >= 0.20f) ? 0.33f : 0.0f);
        }
        else
        {
            roughness = isGltfPbr
            ? saturate(pkt.materialParams.x)
            : clamp(pkt.materialParams.x, 0.04f, 1.0f);
        float legacyGloss = isGltfPbr ? 0.0f : saturate(1.0f - roughness);
        float legacyEnvHint = saturate(pkt.materialParams.y);
        if (!isGltfPbr && (matFlags & 1u) != 0u && pkt.srvHeapIndices.y != 0u)
        {
            Texture2D<float4> normTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(pkt.srvHeapIndices.y, 32767u))];
            SamplerState normSamp = SamplerDescriptorHeap[NonUniformResourceIndex((uPassAux & 0x30u) + (pkt.metaPacked.x & 7u))];
            const float normGlossA = saturate(normTex.SampleGrad(normSamp, input.uv, uvDx, uvDy).a);
            legacyGloss = saturate(legacyGloss * normGlossA);
            roughness = clamp(1.0f - legacyGloss, 0.04f, 1.0f);
        }
        metallic = isGltfPbr
            ? saturate(pkt.materialParams.y)
            : ((roughness <= 0.32f && legacyEnvHint >= 0.25f)
                ? min(max(legacyEnvHint * 1.45f, legacyGloss * 0.65f), 0.75f)
                : saturate(legacyEnvHint * 0.25f));
        float authoredPbrMetallic = isGltfPbr ? saturate(pkt.materialParams.y) : 0.0f;
        const float maxPrimLinAlb = max(primaryLinAlbedo.r, max(primaryLinAlbedo.g, primaryLinAlbedo.b));
        if ((matFlags & 2u) != 0u && pkt.srvHeapIndices.z != 0u)
        {
            float2 ormUv = input.uv;
            float2 ormDx = uvDx;
            float2 ormDy = uvDy;
            if ((matFlags & 262144u) != 0u && pkt.materialParams.w < 0.0f)
            {
                const uint rIdx = uint(-pkt.materialParams.w - 0.5f) * 2u;
                const PrepassRoleUvTransform rTf = firedodoLoadPrepassRoleUvTransform(rIdx);
                ormUv = applyPrepassRoleUv(rTf, input.uv);
                ormDx = float2(dot(rTf.rowU.xy, uvDx), dot(rTf.rowV.xy, uvDx));
                ormDy = float2(dot(rTf.rowU.xy, uvDy), dot(rTf.rowV.xy, uvDy));
            }
            Texture2D<float4> ormTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(pkt.srvHeapIndices.z, 32767u))];
            SamplerState ormSamp = SamplerDescriptorHeap[NonUniformResourceIndex((uPassAux & 0x30u) + (pkt.metaPacked.x & 7u))];
            const float4 ormSample = ormTex.SampleGrad(ormSamp, ormUv, ormDx, ormDy);
            roughness = isGltfPbr
                ? saturate(roughness * ormSample.g)
                : clamp(roughness * ormSample.g, 0.04f, 1.0f);
            const float ormMetal = saturate(ormSample.b);
            authoredPbrMetallic = isGltfPbr ? saturate(authoredPbrMetallic * ormMetal) : 0.0f;
            const bool isLegacyDaeAlphaOrm = explicitMirrorFrag && isGltfPbr &&
                ((matFlags & 16u) != 0u) && (pkt.materialParams.y < 0.05f) &&
                (pkt.baseColorFactor.a <= 0.26f) && (maxPrimLinAlb <= 0.05f) && (ormMetal >= 0.50f);
            metallic = isLegacyDaeAlphaOrm ? ormMetal : saturate(metallic * ormMetal);
        }
        else if ((matFlags & 4096u) != 0u)
        {
            metallic = 0.0f;
            authoredPbrMetallic = 0.0f;
            roughness = clamp(roughness, 0.08f, 0.85f);
        }
        else if ((matFlags & 8u) != 0u && pkt.srvHeapIndices.z != 0u)
        {
            Texture2D<float4> specTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(pkt.srvHeapIndices.z, 32767u))];
            SamplerState specSamp = SamplerDescriptorHeap[NonUniformResourceIndex((uPassAux & 0x30u) + (pkt.metaPacked.x & 7u))];
            const float4 specSample = specTex.SampleGrad(specSamp, input.uv, uvDx, uvDy);
            // Paket 3: In SL legacy Blinn-Phong (materialF.glsl:360), specSample.a modulates envIntensity ONLY,
            // never glossiness (which comes from specular_color.a * bumpMap.a).
            legacyEnvHint = saturate(legacyEnvHint * specSample.a);
            roughness = clamp(1.0f - legacyGloss, 0.04f, 1.0f);
            const float specPeak = max(specSample.r, max(specSample.g, specSample.b));
            metallic = (roughness <= 0.32f)
                ? min(max(legacyEnvHint * 1.35f, specPeak * legacyGloss * 0.75f), 0.75f)
                : saturate(legacyEnvHint * 0.25f);
        }
        // Encode true authored PBR metallic into PrimaryAlbedo flags8 (0.0 for dark dielectric / legacy .dae
        // ORM mirrors so DXR distinguishes untinted dark-glass mirrors from textured metallic PBR mirrors!).
        rawPbrMetallic = isGltfPbr ? authoredPbrMetallic : 0.0f;
        if ((roughness <= 0.22f || (!isGltfPbr && legacyEnvHint >= 0.70f)) && explicitMirrorFrag)
        {
            if (!isGltfPbr)
            {
                encodeMirrorHint = (legacyEnvHint >= 0.25f);
            }
            else if ((matFlags & 16u) != 0u)
            {
                // Translucent PBR: only legacy .dae low-alpha dark-glass ORM mirrors qualify (never glass/patina!).
                encodeMirrorHint = (pkt.materialParams.y < 0.05f) && (pkt.baseColorFactor.a <= 0.26f) &&
                    (maxPrimLinAlb <= 0.05f) && (metallic >= 0.50f);
            }
            else if (metallic >= 0.65f)
            {
                encodeMirrorHint = true;
            }
            else if (roughness <= 0.12f)
            {
                encodeMirrorHint = (maxPrimLinAlb <= 0.05f);
            }
        }
        if (encodeMirrorHint)
        {
            // Bucket 2 (2/3 = 0.6667 in R10G10B10A2_UNORM) is reserved EXCLUSIVELY for verified planar mirrors!
            metallic = 0.67f;
        }
        else
        {
            // Prevent non-mirror glossy materials (0.50 <= m < 0.833 or Legacy Blinn-Phong shiny) from colliding with bucket 2.
            metallic = (!isGltfPbr)
                ? ((metallic >= 0.20f) ? 0.33f : 0.0f)
                : ((metallic >= 0.75f) ? 1.0f : ((metallic >= 0.20f) ? 0.33f : 0.0f));
        }
        }
    }

    const uint arenaMode = (pkt.metaPacked.z >> 30u);
    const bool isRiggedSurf = (arenaMode == 2u) || ((matFlags & 128u) != 0u);
    if ((uPunctualAndWaveBCounts.w & 67108864u) != 0u && !isUnlitFullbright && !explicitMirrorFrag)
    {
        firedodoPrepassApplyWeatherSurface(
            input.worldCamRel + uFrameCameraOriginAndTime.xyz,
            length(input.worldCamRel),
            isRiggedSurf,
            rawPbrMetallic,
            primaryLinAlbedo,
            roughness,
            unitN);
        octNormal = encodeOctahedralUnorm(unitN);
    }
    // Only genuine alpha-blend / 2-pass hair / hashed-alpha rigged cards are cutouts; solid BoM alpha-masked
    // mesh bodies (eBODY Reborn, Maitreya, Legacy) shade identically to opaque addons and stay stable when walking.
    const bool isRiggedCut = isRiggedSurf && ((matFlags & (16u | 256u | 512u | 16384u)) != 0u);
    const bool hasEmissive = isUnlitFullbright ||
        (pkt.pbrEmissiveRgb.w > 0.0f) ||
        (!isGltfPbr && pkt.materialParams.z > 0.0f && (matFlags & 1024u) != 0u);
    // Wildfire R154b: Encode pure isUnlitFullbright distinctly using (!effPbrFlag && hasEmissive && metal2Bit == 3u),
    // which never occurs for any lit surface (metal2Bit == 0 when !effPbrFlag), so ReSTIR DI skips fullbright/neon/lamp
    // surfaces just like PSLitMain while CSDxrBindlessTraceMain still gets valid albedo + hasEmissive + metallic=0.
    const bool effPbrFlag = isGltfPbr && !isUnlitFullbright;
    const uint metal2Bit = isUnlitFullbright ? 3u : (effPbrFlag ? min(uint(rawPbrMetallic * 3.0f + 0.5f), 3u) : 0u);
    const uint flags8 =
        1u |
        (effPbrFlag ? 2u : 0u) |
        (isRiggedSurf ? 4u : 0u) |
        (isRiggedCut ? 8u : 0u) |
        (encodeMirrorHint ? 16u : 0u) |
        (hasEmissive ? 32u : 0u) |
        (metal2Bit << 6u);

    outMrt.velocityPx = motionPx;
    outMrt.thinGBuffer = float4(octNormal.x, octNormal.y, roughness, metallic);
    outMrt.primaryAlbedo = float4(prepassLinearToSrgbRgb(primaryLinAlbedo), float(flags8) * (1.0f / 255.0f));
    return outMrt;
}

)") + std::string(R"(
PSPrepassMrtOut PSDepthThinGBufferVelocityOpaqueBindlessMain(VSPrepassBindlessOut input, bool isFrontFace : SV_IsFrontFace)
{
    const FiredodoGpuDrawPacket pkt = gDrawPackets[input.drawPktIdx];
    firedodoApplyBayerDitherClip(input.positionCS.xy, pkt.metaPacked.y);
    uint matFlags = 0u;
    float litCutoff = 0.0f;
    bindlessResolvePrepassFlagsAndLitCutoff(pkt, matFlags, litCutoff);
    return buildBindlessPrepassMrtOutput(input, pkt, matFlags, false, float3(1.0f, 1.0f, 1.0f), isFrontFace);
}

PSPrepassMrtOut PSDepthThinGBufferVelocityOpaqueMain(VSPrepassBindlessOut input, bool isFrontFace : SV_IsFrontFace)
{
    return PSDepthThinGBufferVelocityOpaqueBindlessMain(input, isFrontFace);
}

PSPrepassMrtOut PSDepthThinGBufferVelocityMaskBindlessMain(VSPrepassBindlessOut input, bool isFrontFace : SV_IsFrontFace)
{
    const float2 uvDx = ddx(input.uv);
    const float2 uvDy = ddy(input.uv);
    const FiredodoGpuDrawPacket pkt = gDrawPackets[input.drawPktIdx];
    firedodoApplyBayerDitherClip(input.positionCS.xy, pkt.metaPacked.y);
    const uint passMode = (uPassModeAndFlags & 0xFFu);
    uint matFlags = 0u;
    float litCutoff = 0.0f;
    bindlessResolvePrepassFlagsAndLitCutoff(pkt, matFlags, litCutoff);

    const uint ditherCov255 = (pkt.metaPacked.y >> 23u) & 0xFFu;
    const bool bayerActive = (ditherCov255 >= 1u && ditherCov255 <= 254u);
    const float fp16Cut = (passMode != 5u && passMode != 6u)
        ? f16tof32(pkt.metaPacked.w & 0xFFFFu)
        : 0.0f;
    const bool isHashedAlpha = (matFlags & 16384u) != 0u;
    const bool hasAlphaTest = !bayerActive ||
        isHashedAlpha ||
        litCutoff > 0.0f ||
        fp16Cut > 0.0f ||
        usesAuthoredPbrMask(matFlags) ||
        passMode == 5u ||
        passMode == 6u ||
        (matFlags & (16u | 256u | 512u)) != 0u;

    bool hasSampledAlbedo = false;
    float3 sampledAlbedoRgb = float3(1.0f, 1.0f, 1.0f);
    if (hasAlphaTest)
    {
        Texture2D<float4> albedoTex = ResourceDescriptorHeap[NonUniformResourceIndex(uSrvHeapFrameBase + min(pkt.srvHeapIndices.x, 32767u))];
        SamplerState samp = SamplerDescriptorHeap[NonUniformResourceIndex((uPassAux & 0x30u) + (pkt.metaPacked.x & 7u))];
        const float4 texSample = albedoTex.SampleGrad(samp, input.uv, uvDx, uvDy);
        hasSampledAlbedo = true;
        sampledAlbedoRgb = texSample.rgb;

        if (isHashedAlpha)
        {
            const float alpha = texSample.a * input.vertColor.a * pkt.baseColorFactor.a;
            const float3 hashedWorldPos = input.worldCamRel + uFrameCameraOriginAndTime.xyz;
            const float threshold = firedodoHashedAlphaThreshold(hashedWorldPos, (uint)uWaveDVisualParams.w);
            clip(alpha - threshold);
        }
        else
        {
            float prepassCutoff = (fp16Cut > 0.0f) ? fp16Cut : litCutoff;
            if (prepassCutoff <= 0.0f)
            {
                prepassCutoff = 0.5f;
            }
            if (passMode != 5u && passMode != 6u && prepassCutoff >= 0.02f && (matFlags & (256u | 512u)) == 0u)
            {
                uint texW = 0u, texH = 0u;
                albedoTex.GetDimensions(texW, texH);
                const float2 texDims = float2((texW > 0u) ? float(texW) : 512.0f, (texH > 0u) ? float(texH) : 512.0f);
                const float2 dxTex = uvDx * texDims;
                const float2 dyTex = uvDy * texDims;
                const float estMip = 0.5f * log2(max(max(dot(dxTex, dxTex), dot(dyTex, dyTex)), 1e-8f));
                const float mipRelax = saturate((estMip - 1.0f) * 0.30f);
                const float distRelax = saturate((length(input.worldCamRel) - 28.0f) * 0.015f) * 0.65f;
                const float relaxT = max(mipRelax, distRelax);
                prepassCutoff = lerp(prepassCutoff, min(prepassCutoff, max(0.32f, prepassCutoff * 0.65f)), relaxT);
            }

            if (usesAuthoredPbrMask(matFlags))
            {
                precise float authoredAlpha = texSample.a * pkt.baseColorFactor.a;
                if (authoredAlpha < prepassCutoff)
                {
                    discard;
                }
            }
            else
            {
                const float alpha = texSample.a * input.vertColor.a * pkt.baseColorFactor.a;
                clip(alpha - prepassCutoff);
                if ((matFlags & 512u) != 0u && alpha >= 0.97f)
                {
                    discard;
                }
            }
        }
    }

    return buildBindlessPrepassMrtOutput(input, pkt, matFlags, hasSampledAlbedo, sampledAlbedoRgb, isFrontFace);
}

PSPrepassMrtOut PSDepthThinGBufferVelocityMaskMain(VSPrepassBindlessOut input, bool isFrontFace : SV_IsFrontFace)
{
    return PSDepthThinGBufferVelocityMaskBindlessMain(input, isFrontFace);
}
)");
    return kBindlessPrepassHlsl.c_str();
}

const char* firedodoGetPersistentSceneScatterComputeHlsl() noexcept
{
    static const std::string kPersistentSceneScatterHlsl = std::string(R"(
cbuffer ScatterSceneCB : register(b0)
{
    uint uDirtyPacketCount;
    uint uDirtyBoundsCount;
    uint uDirtyLodCount;
    uint uPad0;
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

struct FiredodoGpuCullBounds
{
    float3 minCamRel;
    uint   indexCount;
    float3 maxCamRel;
    uint   firstIndex;
    float3 prevDeltaCamRel;
    float  prevExtentPad;
    int    baseVertex;
    uint   drawPacketIdx;
    uint   packedBuckets;
    uint   cullFlags;
};

struct FiredodoGpuLodEntry
{
    uint4 lodFirstIndex;
    uint4 lodIndexCount;
    int4  lodBaseVertex;
    float lodRadius;
    uint  availLodMask;
    uint  sceneFlags;
    uint  pad0;
};

struct FiredodoGpuDirtyPacketUpdate
{
    uint                  dstSlot;
    uint3                 pad;
    FiredodoGpuDrawPacket packet;
};

struct FiredodoGpuDirtyBoundsUpdate
{
    uint                  dstSlot;
    uint3                 pad;
    FiredodoGpuCullBounds bounds;
};

struct FiredodoGpuDirtyLodUpdate
{
    uint                dstSlot;
    uint3               pad;
    FiredodoGpuLodEntry lod;
};

StructuredBuffer<FiredodoGpuDirtyPacketUpdate> gDirtyPackets : register(t0);
StructuredBuffer<FiredodoGpuDirtyBoundsUpdate> gDirtyBounds  : register(t1);
StructuredBuffer<FiredodoGpuDirtyLodUpdate>    gDirtyLods    : register(t2);

RWStructuredBuffer<FiredodoGpuDrawPacket> gScenePacketsOut : register(u0);
RWStructuredBuffer<FiredodoGpuCullBounds> gSceneBoundsOut  : register(u1);
RWStructuredBuffer<FiredodoGpuLodEntry>   gSceneLodsOut    : register(u2);

[numthreads(64, 1, 1)]
void CSScatterSceneUpdatesMain(uint3 dtid : SV_DispatchThreadID)
{
    const uint tid = dtid.x;
    if (tid < uDirtyPacketCount)
    {
        const FiredodoGpuDirtyPacketUpdate u = gDirtyPackets[tid];
        gScenePacketsOut[u.dstSlot] = u.packet;
    }
    if (tid < uDirtyBoundsCount)
    {
        const FiredodoGpuDirtyBoundsUpdate u = gDirtyBounds[tid];
        gSceneBoundsOut[u.dstSlot] = u.bounds;
    }
    if (tid < uDirtyLodCount)
    {
        const FiredodoGpuDirtyLodUpdate u = gDirtyLods[tid];
        gSceneLodsOut[u.dstSlot] = u.lod;
    }
}
)");
    return kPersistentSceneScatterHlsl.c_str();
}

const char* firedodoGetBindlessIndirectCullComputeHlsl() noexcept
{
    // Exact 64-byte FiredodoGpuCullBounds layout (matches C++ static_assert(sizeof == 64)):
    //   [ 0..11] float3 minCamRel          [12..15] uint indexCount
    //   [16..27] float3 maxCamRel          [28..31] uint firstIndex
    //   [32..43] float3 prevDeltaCamRel    [44..47] float prevExtentPad
    //   [48..51] int    baseVertex         [52..55] uint drawPacketIdx
    //   [56..59] uint   packedBuckets      (low16=prepassBucket [0..5, 0xFFFF=none], high16=litBucket [0..14, 0xFFFF=none])
    //   [60..63] uint   cullFlags          (bit0=hasFiniteBounds, bit1=isTerrainOrUnbounded, bit2=isRiggedSkinned,
    //                                       bit3=isLegacyZPulledMask, bit4=forceVisible)
    //
    // Exact 24-byte FiredodoGpuIndirectDrawCmd layout (matches D3D12 CONSTANT(1) + DRAW_INDEXED):
    //   [ 0] uint drawPacketIndex
    //   [ 4] uint IndexCountPerInstance
    //   [ 8] uint InstanceCount
    //   [12] uint StartIndexLocation
    //   [16] int  BaseVertexLocation
    //   [20] uint StartInstanceLocation
    //
    // Strict per-entry SRV/UAV isolation (0 D3D12 Debug Layer barrier conflicts):
    //   - CSCullClassifyStage1Main : reads t0 (gCullBounds), t1 (gHiZPyramid); writes u0 (uVisFlagsOut), u1 (uGroupCountsOrOffsetsOut)
    //   - CSCullClassifyStage2Main : reads t0 (gCullBounds), t1 (gHiZPyramid), t2 (tVisFlagsIn); writes u0, u1
    //   - CSBucketPrefixScanMain   : reads t3 (tGroupCountsIn); writes u1 (uGroupOffsetsOut), u2 (uOutBucketCounts)
    //   - CSEmitIndirectOrderedMain: reads t0 (gCullBounds), t2 (tVisFlagsIn), t3 (tGroupOffsetsIn); writes u3 (uOutIndirectArgs)
    static const std::string kBindlessIndirectCullComputeHlsl = std::string(R"(
cbuffer IndirectCullCB : register(b0)
{
    float4 uCullCurrVpRows[4];          // dwords  0..15 (row-major or col-packed auto-detected)
    float4 uCullPrevVpForCamRelRows[4]; // dwords 16..31
    uint2  uHiZMip0Dim;                 // dwords 32..33
    uint   uHiZMipCount;                // dword  34
    uint   uDrawCount;                  // dword  35
    uint   uCullModeFlags;              // dword  36: bit0=reverseZ, bit1=hasValidPrevHiZ, bit2=stage2LitOnly, bit3=forceAllVisible, bit8=worldSpaceAndLod
    float  uCullNearZ;                  // dword  37
    uint   uMaxDrawsPerBucket;          // dword  38 (0 => max(uDrawCount, 1))
    uint   uBucketCountAndBase;         // dword  39: low16=activeBucketCount (<=24), high16=firstBucketSlotBase
    float3 uCameraOriginWorld;          // dwords 40..42
    float  uLodFactor;                  // dword  43
};

struct FiredodoGpuCullBounds
{
    float3 minCamRel;
    uint   indexCount;
    float3 maxCamRel;
    uint   firstIndex;
    float3 prevDeltaCamRel;
    float  prevExtentPad;
    int    baseVertex;
    uint   drawPacketIdx;
    uint   packedBuckets;
    uint   cullFlags;
};

struct FiredodoGpuLodEntry
{
    uint4 lodFirstIndex;
    uint4 lodIndexCount;
    int4  lodBaseVertex;
    float lodRadius;
    uint  availLodMask;
    uint  sceneFlags;
    uint  pad0;
};

StructuredBuffer<FiredodoGpuCullBounds> gCullBounds              : register(t0);
Texture2D<float>                        gHiZPyramid              : register(t1);
ByteAddressBuffer                       tVisFlagsIn              : register(t2);
ByteAddressBuffer                       tGroupCountsIn           : register(t3);
StructuredBuffer<FiredodoGpuLodEntry>   gLodTable                : register(t4);
StructuredBuffer<uint>                  gOrderedSceneSlots       : register(t5);

RWByteAddressBuffer                     uVisFlagsOut             : register(u0);
RWByteAddressBuffer                     uGroupCountsOrOffsetsOut : register(u1);
RWByteAddressBuffer                     uOutBucketCounts         : register(u2);
RWByteAddressBuffer                     uOutIndirectArgs         : register(u3);

FiredodoGpuCullBounds toCamRelCullBounds(FiredodoGpuCullBounds b)
{
    if ((uCullModeFlags & 256u) != 0u && (b.cullFlags & 1u) != 0u)
    {
        b.minCamRel -= uCameraOriginWorld;
        b.maxCamRel -= uCameraOriginWorld;
    }
    return b;
}

uint resolveGpuLodForDraw(
    FiredodoGpuCullBounds rawWorldOrCamBounds,
    out uint outIndexCount,
    out uint outFirstIndex,
    out int outBaseVertex)
{
    outIndexCount = rawWorldOrCamBounds.indexCount;
    outFirstIndex = rawWorldOrCamBounds.firstIndex;
    outBaseVertex = rawWorldOrCamBounds.baseVertex;
    if ((uCullModeFlags & 256u) == 0u || (rawWorldOrCamBounds.cullFlags & 1u) == 0u)
    {
        return 0u;
    }
    const FiredodoGpuLodEntry lodEntry = gLodTable[rawWorldOrCamBounds.drawPacketIdx];
    if ((lodEntry.sceneFlags & 1u) == 0u)
    {
        return 0u;
    }
    const float3 camRelCenter = 0.5f * (rawWorldOrCamBounds.minCamRel + rawWorldOrCamBounds.maxCamRel) - uCameraOriginWorld;
    const float3 aabbNearest = clamp(uCameraOriginWorld, rawWorldOrCamBounds.minCamRel, rawWorldOrCamBounds.maxCamRel);
    const float aabbSurfDist = length(aabbNearest - uCameraOriginWorld);
    const float camDist = (aabbSurfDist <= 4.0f)
        ? aabbSurfDist
        : min(length(camRelCenter), aabbSurfDist + max(lodEntry.lodRadius * 0.5f, 1.0f));
    float effDist = max(camDist, 0.01f);
    const float rampDist = max(uLodFactor * 2.0f, 0.01f);
    if (effDist < rampDist)
    {
        const float r = effDist / rampDist;
        effDist = r * r * rampDist;
    }
    effDist *= 1.04719755f; // Match LLVOVolume::calcLOD() F_PI / 3.0f
    const float tanAngle = (uLodFactor * lodEntry.lodRadius) / max(effDist, 0.01f);
    uint targetLod = 3u;
    if (tanAngle <= 0.03f)
    {
        targetLod = 0u;
    }
    else if (tanAngle <= 0.06f)
    {
        targetLod = 1u;
    }
    else if (tanAngle <= 0.24f)
    {
        targetLod = 2u;
    }
    const uint avail = lodEntry.availLodMask & 15u;
    uint chosenLod = targetLod;
    bool found = (avail == 0u) || ((avail & (1u << targetLod)) != 0u);
    [unroll]
    for (uint d = 1u; d <= 3u; ++d)
    {
        if (!found && targetLod + d <= 3u && (avail & (1u << (targetLod + d))) != 0u)
        {
            chosenLod = targetLod + d;
            found = true;
        }
        if (!found && targetLod >= d && (avail & (1u << (targetLod - d))) != 0u)
        {
            chosenLod = targetLod - d;
            found = true;
        }
    }
    const uint ic = lodEntry.lodIndexCount[chosenLod];
    if (ic >= 3u)
    {
        outIndexCount = ic;
        outFirstIndex = lodEntry.lodFirstIndex[chosenLod];
        outBaseVertex = lodEntry.lodBaseVertex[chosenLod];
    }
    return chosenLod;
}

static const uint kMaxActiveBuckets = 24u;
static const uint kVisStateFrustumCulled   = 0u;
static const uint kVisStatePrepassEarly    = 1u;
static const uint kVisStateCandidateRetest = 2u;

bool isVpColumnPacked(float4 vpRows[4])
{
    const float row3LenSq = dot(vpRows[3].xyz, vpRows[3].xyz);
    const float3 wVec = float3(vpRows[0].w, vpRows[1].w, vpRows[2].w);
    const float colWLenSq = dot(wVec, wVec);
    return (abs(colWLenSq - 1.0f) < 1e-2f) && (abs(row3LenSq - 1.0f) >= 1e-2f);
}

float4 projectCamRelPoint(float3 p, float4 vpRows[4], bool colPacked)
{
    const float4 p4 = float4(p, 1.0f);
    return colPacked
        ? (p.x * vpRows[0] + p.y * vpRows[1] + p.z * vpRows[2] + vpRows[3])
        : float4(dot(vpRows[0], p4), dot(vpRows[1], p4), dot(vpRows[2], p4), dot(vpRows[3], p4));
}

bool shouldBypassAllCulling(FiredodoGpuCullBounds b)
{
    if ((uCullModeFlags & 8u) != 0u)
    {
        return true;
    }
    if ((b.cullFlags & 1u) == 0u || (b.cullFlags & (2u | 16u)) != 0u)
    {
        return true;
    }
    if (!all(isfinite(b.minCamRel)) || !all(isfinite(b.maxCamRel)) || any(b.minCamRel > b.maxCamRel))
    {
        return true;
    }
    const float3 halfExt = 0.5f * (b.maxCamRel - b.minCamRel);
    const float maxExt = max(halfExt.x, max(halfExt.y, halfExt.z));
    if (maxExt >= 64.0f)
    {
        return true;
    }
    return false;
}
)") + std::string(R"(
void computeInflatedCamRelBounds(FiredodoGpuCullBounds b, out float3 outMin, out float3 outMax)
{
    float pad = 0.0f;
    if ((b.cullFlags & 4u) != 0u)
    {
        pad = max(pad, 0.05f);
    }
    if ((b.cullFlags & 8u) != 0u)
    {
        pad = max(pad, 0.10f);
    }
    outMin = b.minCamRel - pad.xxx;
    outMax = b.maxCamRel + pad.xxx;
}

bool isCameraInsideBounds(float3 boxMin, float3 boxMax)
{
    return all(float3(0.0f, 0.0f, 0.0f) >= (boxMin - 0.50f)) &&
           all(float3(0.0f, 0.0f, 0.0f) <= (boxMax + 0.50f));
}

// Evaluates 6-plane frustum outcodes and projects screen-space UV + nearest NDC depth.
// Returns false iff all 8 corners lie outside a common frustum clip plane.
bool testFrustumAndProjectBox(
    float3 boxMin,
    float3 boxMax,
    float4 vpRows[4],
    bool reverseZ,
    float effNearW,
    out bool outSkipHiZ,
    out float2 outClampedMinUv,
    out float2 outClampedMaxUv,
    out float outNearestDepth)
{
    outSkipHiZ = false;
    outClampedMinUv = float2(0.0f, 0.0f);
    outClampedMaxUv = float2(1.0f, 1.0f);
    outNearestDepth = reverseZ ? 1.0f : 0.0f;

    if (isCameraInsideBounds(boxMin, boxMax))
    {
        outSkipHiZ = true;
        return true;
    }

    const bool colPacked = isVpColumnPacked(vpRows);
    uint andOutcode = 0x3Fu;
    bool anyPositiveW = false;
    bool anyNearStraddle = false;
    float2 minUv = float2(1e9f, 1e9f);
    float2 maxUv = float2(-1e9f, -1e9f);
    float closestDepth = reverseZ ? 0.0f : 1.0f;

    [unroll]
    for (uint ci = 0u; ci < 8u; ++ci)
    {
        const float3 corner = float3(
            ((ci & 1u) != 0u) ? boxMax.x : boxMin.x,
            ((ci & 2u) != 0u) ? boxMax.y : boxMin.y,
            ((ci & 4u) != 0u) ? boxMax.z : boxMin.z);
        const float4 clip = projectCamRelPoint(corner, vpRows, colPacked);

        uint code = 0u;
        if (clip.x < -clip.w) code |= 1u;
        if (clip.x >  clip.w) code |= 2u;
        if (clip.y < -clip.w) code |= 4u;
        if (clip.y >  clip.w) code |= 8u;
        if (reverseZ)
        {
            if (clip.z > clip.w) code |= 16u;
            if (clip.z < 0.0f)   code |= 32u;
        }
        else
        {
            if (clip.z < 0.0f)   code |= 16u;
            if (clip.z > clip.w) code |= 32u;
        }
        andOutcode &= code;

        if (clip.w > 0.0f)
        {
            anyPositiveW = true;
        }
        if (clip.w <= effNearW)
        {
            anyNearStraddle = true;
        }
        else
        {
            const float invW = 1.0f / clip.w;
            const float2 ndc = clip.xy * invW;
            const float ndcZ = saturate(clip.z * invW);
            const float2 uv = float2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f);
            minUv = min(minUv, uv);
            maxUv = max(maxUv, uv);
            closestDepth = reverseZ ? max(closestDepth, ndcZ) : min(closestDepth, ndcZ);
        }
    }

    if (!anyPositiveW || andOutcode != 0u)
    {
        return false;
    }

    if (anyNearStraddle)
    {
        outSkipHiZ = true;
        return true;
    }

    if (maxUv.x <= 0.0f || minUv.x >= 1.0f || maxUv.y <= 0.0f || minUv.y >= 1.0f)
    {
        return false;
    }

    outClampedMinUv = saturate(minUv);
    outClampedMaxUv = saturate(maxUv);
    const float2 uvSpan = outClampedMaxUv - outClampedMinUv;
    if ((uvSpan.x * uvSpan.y) > 0.50f)
    {
        outSkipHiZ = true;
    }
    outNearestDepth = closestDepth;
    return true;
}

bool isOccludedInHiZ(
    float2 clampedMinUv,
    float2 clampedMaxUv,
    float nearestDepthIn,
    bool reverseZ,
    bool applyZPullMargin)
{
    if (uHiZMipCount == 0u || uHiZMip0Dim.x == 0u || uHiZMip0Dim.y == 0u)
    {
        return false;
    }

    float aabbNearestDepth = nearestDepthIn;
    if (applyZPullMargin)
    {
        aabbNearestDepth = reverseZ
            ? saturate(aabbNearestDepth + 0.001f)
            : saturate(aabbNearestDepth - 0.001f);
    }

    const float2 mip0SizeF = float2(uHiZMip0Dim);
    const float2 uvSpan = clampedMaxUv - clampedMinUv;
    const float2 bboxSizePx = uvSpan * mip0SizeF;
    const float maxSidePx = max(max(bboxSizePx.x, bboxSizePx.y), 1.0f);
    const uint maxMip = uHiZMipCount - 1u;
    uint mip = min((uint)max(0.0f, ceil(log2(maxSidePx))), maxMip);

    int2 tMin = int2(0, 0);
    int2 tMax = int2(0, 0);
    bool footprintFits = false;

    for (uint attempt = 0u; attempt < 2u; ++attempt)
    {
        uint mipW = 1u, mipH = 1u, numLevels = 1u;
        gHiZPyramid.GetDimensions(mip, mipW, mipH, numLevels);
        mipW = max(mipW, 1u);
        mipH = max(mipH, 1u);

        const uint2 minPx0 = uint2(clamp(int2(floor(clampedMinUv * mip0SizeF)), int2(0, 0), int2(uHiZMip0Dim) - int2(1, 1)));
        const uint2 maxPx0 = uint2(clamp(int2(floor(min(clampedMaxUv * mip0SizeF, mip0SizeF - 1e-4f))), int2(0, 0), int2(uHiZMip0Dim) - int2(1, 1)));

        const int2 maxMipCoord = int2(int(mipW) - 1, int(mipH) - 1);
        const int2 uvMinT = clamp(int2(floor(clampedMinUv * float2(mipW, mipH))), int2(0, 0), maxMipCoord);
        const int2 uvMaxT = clamp(int2(floor(min(clampedMaxUv * float2(mipW, mipH), float2(mipW, mipH) - 1e-4f))), int2(0, 0), maxMipCoord);
        const int2 shiftMinT = clamp(int2(minPx0 >> mip), int2(0, 0), maxMipCoord);
        const int2 shiftMaxT = clamp(int2(maxPx0 >> mip), int2(0, 0), maxMipCoord);

        tMin = min(uvMinT, shiftMinT);
        tMax = max(uvMaxT, shiftMaxT);
        if ((tMax.x - tMin.x) <= 2 && (tMax.y - tMin.y) <= 2)
        {
            footprintFits = true;
            break;
        }
        if (mip < maxMip)
        {
            ++mip;
        }
        else
        {
            break;
        }
    }

    if (!footprintFits)
    {
        return false;
    }

    float hiZFarthest = reverseZ ? 1.0f : 0.0f;
    for (int ty = tMin.y; ty <= tMax.y; ++ty)
    {
        for (int tx = tMin.x; tx <= tMax.x; ++tx)
        {
            const float hz = gHiZPyramid.Load(int3(tx, ty, int(mip)));
            hiZFarthest = reverseZ ? min(hiZFarthest, hz) : max(hiZFarthest, hz);
        }
    }

    if (reverseZ)
    {
        return (hiZFarthest > 1e-6f) && (aabbNearestDepth < (hiZFarthest - 2e-5f));
    }
    return (hiZFarthest < 0.999999f) && (aabbNearestDepth > (hiZFarthest + 2e-5f));
}

groupshared uint sClassifyBucketMask[64];
groupshared uint sClassifyWaveOr[16];
groupshared uint sInstBucketMask[64];
groupshared uint sInstFirstIdx[64];
groupshared uint sInstIdxCnt[64];
groupshared int  sInstBaseVert[64];
groupshared uint sInstPktIdx[64];

// Round 55 (Gap G14): coalesce consecutive visible static draws in the 64-thread group that share
// identical bucketMask + (firstIndex, indexCount, baseVertex) and contiguous drawPacketIdx into
// instanced runs of up to 16 instances. Followers clear bucketMask (preserving visState in bits 28..31)
// and run heads return extraInst = runLen - 1 in bits 24..27 for CSEmitIndirectOrderedMain.
void coalesceGroupStaticInstances(
    uint tid,
    inout uint ioBucketMask,
    bool staticInstEligible,
    uint effFirstIndex,
    uint effIndexCount,
    int  effBaseVertex,
    uint drawPacketIdx,
    out uint outExtraInst)
{
    outExtraInst = 0u;
    if ((uCullModeFlags & 1024u) == 0u)
    {
        return;
    }
    const bool elig = staticInstEligible && (ioBucketMask != 0u) && (effIndexCount > 0u);
    sInstBucketMask[tid] = elig ? ioBucketMask : 0u;
    sInstFirstIdx[tid]   = effFirstIndex;
    sInstIdxCnt[tid]     = effIndexCount;
    sInstBaseVert[tid]   = effBaseVertex;
    sInstPktIdx[tid]     = drawPacketIdx;
    GroupMemoryBarrierWithGroupSync();

    if (!elig)
    {
        return;
    }

    uint chainStart = tid;
    [loop]
    while (chainStart > 0u)
    {
        const uint prev = chainStart - 1u;
        if (sInstBucketMask[prev] == ioBucketMask &&
            sInstFirstIdx[prev] == effFirstIndex &&
            sInstIdxCnt[prev] == effIndexCount &&
            sInstBaseVert[prev] == effBaseVertex &&
            (sInstPktIdx[prev] + (tid - prev)) == drawPacketIdx)
        {
            chainStart = prev;
        }
        else
        {
            break;
        }
    }

    const uint posInChain = tid - chainStart;
    if ((posInChain & 15u) != 0u)
    {
        ioBucketMask = 0u;
        outExtraInst = 0u;
        return;
    }

    uint runLen = 1u;
    [loop]
    while (runLen < 16u && (tid + runLen) < 64u)
    {
        const uint nxt = tid + runLen;
        if (sInstBucketMask[nxt] == ioBucketMask &&
            sInstFirstIdx[nxt] == effFirstIndex &&
            sInstIdxCnt[nxt] == effIndexCount &&
            sInstBaseVert[nxt] == effBaseVertex &&
            sInstPktIdx[nxt] == (drawPacketIdx + runLen))
        {
            ++runLen;
        }
        else
        {
            break;
        }
    }
    outExtraInst = runLen - 1u;
}

void writeGroupBucketCounts(uint tid, uint gidX, uint bucketMask)
{
    sClassifyBucketMask[tid] = bucketMask;
#if (__SHADER_TARGET_MAJOR >= 6) && !defined(FIREDODO_DISABLE_WAVE_INTRINSICS)
    const uint laneCount = WaveGetLaneCount();
    const uint waveIdx = tid / laneCount;
    const uint numWaves = (64u + laneCount - 1u) / laneCount;
    const uint waveOr = WaveActiveBitOr(bucketMask);
    if (WaveIsFirstLane())
    {
        sClassifyWaveOr[waveIdx] = waveOr;
    }
#endif
    GroupMemoryBarrierWithGroupSync();

    const uint activeBuckets = min(uBucketCountAndBase & 0xFFFFu, kMaxActiveBuckets);
    if (tid < activeBuckets)
    {
#if (__SHADER_TARGET_MAJOR >= 6) && !defined(FIREDODO_DISABLE_WAVE_INTRINSICS)
        uint groupOr = 0u;
        for (uint w = 0u; w < numWaves; ++w)
        {
            groupOr |= sClassifyWaveOr[w];
        }
        if (((groupOr >> tid) & 1u) == 0u)
        {
            uGroupCountsOrOffsetsOut.Store((gidX * kMaxActiveBuckets + tid) * 4u, 0u);
            return;
        }
#endif
        uint lo = 0u;
        uint hi = 0u;
        [unroll]
        for (uint k = 0u; k < 32u; ++k)
        {
            lo |= (((sClassifyBucketMask[k] >> tid) & 1u) << k);
            hi |= (((sClassifyBucketMask[k + 32u] >> tid) & 1u) << k);
        }
        const uint totalInGroup = countbits(lo) + countbits(hi);
        uGroupCountsOrOffsetsOut.Store((gidX * kMaxActiveBuckets + tid) * 4u, totalInGroup);
    }
}
)") + std::string(R"(
[numthreads(64, 1, 1)]
void CSCullClassifyStage1Main(
    uint3 dtid : SV_DispatchThreadID,
    uint3 gtid : SV_GroupThreadID,
    uint3 gid  : SV_GroupID)
{
    const uint drawIdx = dtid.x;
    const uint tid = gtid.x;
    uint visState = kVisStateFrustumCulled;
    uint bucketMask = 0u;
    uint effFirstIndex = 0u;
    uint effIndexCount = 0u;
    int  effBaseVertex = 0;
    uint drawPktIdxForInst = 0u;
    bool staticInstEligible = false;

    if (drawIdx < uDrawCount)
    {
        uint slotIdx = drawIdx;
        [branch]
        if ((uCullModeFlags & 512u) != 0u)
        {
            slotIdx = gOrderedSceneSlots[drawIdx];
        }
        const FiredodoGpuCullBounds bRaw = gCullBounds[slotIdx];
        const FiredodoGpuCullBounds b = toCamRelCullBounds(bRaw);
        const bool skipMain = ((uCullModeFlags & 256u) != 0u) && ((b.cullFlags & 65536u) != 0u);
        effIndexCount = b.indexCount;
        effFirstIndex = b.firstIndex;
        effBaseVertex = b.baseVertex;
        drawPktIdxForInst = b.drawPacketIdx;
        staticInstEligible = ((b.cullFlags & (4u | 8u)) == 0u);
        if (!skipMain && effIndexCount > 0u)
        {
            resolveGpuLodForDraw(bRaw, effIndexCount, effFirstIndex, effBaseVertex);
        }
        const uint reqShadowCasterMask = (uCullModeFlags & (32u | 64u));
        const bool casterAllowed = (reqShadowCasterMask == 0u) ||
                                   ((b.cullFlags & (32u | 64u)) == 0u) ||
                                   ((b.cullFlags & reqShadowCasterMask) != 0u);
        if (!skipMain && effIndexCount > 0u && casterAllowed)
        {
            const bool reverseZ = (uCullModeFlags & 1u) != 0u;
            const bool hasValidPrevHiZ = (uCullModeFlags & 2u) != 0u;
            const float effNearW = max(uCullNearZ, 0.05f);
            const bool zPullMargin = (b.cullFlags & (4u | 8u)) != 0u;

            if (shouldBypassAllCulling(b))
            {
                visState = kVisStatePrepassEarly;
            }
            else
            {
                float3 currMin = float3(0.0f, 0.0f, 0.0f);
                float3 currMax = float3(0.0f, 0.0f, 0.0f);
                computeInflatedCamRelBounds(b, currMin, currMax);

                bool skipCurrHiZ = false;
                float2 currMinUv = float2(0.0f, 0.0f);
                float2 currMaxUv = float2(1.0f, 1.0f);
                float currNearestZ = 0.0f;
                const bool inCurrFrustum = testFrustumAndProjectBox(
                    currMin, currMax, uCullCurrVpRows, reverseZ, effNearW,
                    skipCurrHiZ, currMinUv, currMaxUv, currNearestZ);

                if (inCurrFrustum)
                {
                    if (!hasValidPrevHiZ || isCameraInsideBounds(currMin, currMax))
                    {
                        visState = kVisStatePrepassEarly;
                    }
                    else
                    {
                        const float extraPad = max(b.prevExtentPad, 0.0f);
                        const float3 prevMovedMin = currMin + b.prevDeltaCamRel - extraPad.xxx;
                        const float3 prevMovedMax = currMax + b.prevDeltaCamRel + extraPad.xxx;
                        const float3 unionMin = min(currMin, prevMovedMin);
                        const float3 unionMax = max(currMax, prevMovedMax);

                        bool skipPrevHiZ = false;
                        float2 prevMinUv = float2(0.0f, 0.0f);
                        float2 prevMaxUv = float2(1.0f, 1.0f);
                        float prevNearestZ = 0.0f;
                        const bool inPrevFrustum = testFrustumAndProjectBox(
                            unionMin, unionMax, uCullPrevVpForCamRelRows, reverseZ, effNearW,
                            skipPrevHiZ, prevMinUv, prevMaxUv, prevNearestZ);

                        if (!inPrevFrustum || skipPrevHiZ)
                        {
                            // Disoccluded from outside previous frustum or straddling near/foreground -> Prepass_Early!
                            visState = kVisStatePrepassEarly;
                        }
                        else
                        {
                            const bool prevOccluded = isOccludedInHiZ(
                                prevMinUv, prevMaxUv, prevNearestZ, reverseZ, zPullMargin);
                            visState = prevOccluded ? kVisStateCandidateRetest : kVisStatePrepassEarly;
                        }
                    }
                }
            }

            if (visState == kVisStatePrepassEarly)
            {
                const uint prepassBucket = (b.packedBuckets & 0xFFFFu);
                if (prepassBucket < 6u)
                {
                    bucketMask |= (1u << prepassBucket);
                }
            }
        }
    }

    uint extraInstStage1 = 0u;
    coalesceGroupStaticInstances(
        tid, bucketMask, staticInstEligible, effFirstIndex, effIndexCount, effBaseVertex, drawPktIdxForInst, extraInstStage1);
    if (drawIdx < uDrawCount)
    {
        uVisFlagsOut.Store(drawIdx * 4u, bucketMask | ((extraInstStage1 & 0xFu) << 24u) | (visState << 28u));
    }

    writeGroupBucketCounts(tid, gid.x, bucketMask);
}

[numthreads(64, 1, 1)]
void CSCullClassifyStage2Main(
    uint3 dtid : SV_DispatchThreadID,
    uint3 gtid : SV_GroupThreadID,
    uint3 gid  : SV_GroupID)
{
    const uint drawIdx = dtid.x;
    const uint tid = gtid.x;
    uint bucketMask = 0u;
    uint visState = kVisStateFrustumCulled;
    uint effFirstIndex = 0u;
    uint effIndexCount = 0u;
    int  effBaseVertex = 0;
    uint drawPktIdxForInst = 0u;
    bool staticInstEligible = false;

    if (drawIdx < uDrawCount)
    {
        const uint prevWord = tVisFlagsIn.Load(drawIdx * 4u);
        visState = (prevWord >> 28u);

        if (visState == kVisStatePrepassEarly || visState == kVisStateCandidateRetest)
        {
            uint slotIdx = drawIdx;
            [branch]
            if ((uCullModeFlags & 512u) != 0u)
            {
                slotIdx = gOrderedSceneSlots[drawIdx];
            }
            const FiredodoGpuCullBounds bRaw = gCullBounds[slotIdx];
            const FiredodoGpuCullBounds b = toCamRelCullBounds(bRaw);
            const bool skipMain = ((uCullModeFlags & 256u) != 0u) && ((b.cullFlags & 65536u) != 0u);
            effIndexCount = b.indexCount;
            effFirstIndex = b.firstIndex;
            effBaseVertex = b.baseVertex;
            drawPktIdxForInst = b.drawPacketIdx;
            staticInstEligible = ((b.cullFlags & (4u | 8u)) == 0u);
            if (!skipMain && effIndexCount > 0u)
            {
                resolveGpuLodForDraw(bRaw, effIndexCount, effFirstIndex, effBaseVertex);
            }
            const uint reqShadowCasterMask = (uCullModeFlags & (32u | 64u));
            const bool casterAllowed = (reqShadowCasterMask == 0u) ||
                                       ((b.cullFlags & (32u | 64u)) == 0u) ||
                                       ((b.cullFlags & reqShadowCasterMask) != 0u);
            if (!skipMain && effIndexCount > 0u && casterAllowed)
            {
                const bool reverseZ = (uCullModeFlags & 1u) != 0u;
                const bool litOnlyMode = (uCullModeFlags & 4u) != 0u;
                const float effNearW = max(uCullNearZ, 0.05f);
                const bool zPullMargin = (b.cullFlags & (4u | 8u)) != 0u;

                bool visibleNow = false;
                if (shouldBypassAllCulling(b))
                {
                    visibleNow = true;
                }
                else
                {
                    float3 currMin = float3(0.0f, 0.0f, 0.0f);
                    float3 currMax = float3(0.0f, 0.0f, 0.0f);
                    computeInflatedCamRelBounds(b, currMin, currMax);

                    bool skipCurrHiZ = false;
                    float2 currMinUv = float2(0.0f, 0.0f);
                    float2 currMaxUv = float2(1.0f, 1.0f);
                    float currNearestZ = 0.0f;
                    const bool inCurrFrustum = testFrustumAndProjectBox(
                        currMin, currMax, uCullCurrVpRows, reverseZ, effNearW,
                        skipCurrHiZ, currMinUv, currMaxUv, currNearestZ);

                    if (inCurrFrustum)
                    {
                        visibleNow = skipCurrHiZ || !isOccludedInHiZ(
                            currMinUv, currMaxUv, currNearestZ, reverseZ, zPullMargin);
                    }
                }

                if (visibleNow)
                {
                    const uint prepassBucket = (b.packedBuckets & 0xFFFFu);
                    const uint litBucket = (b.packedBuckets >> 16u);
                    if (litOnlyMode)
                    {
                        if (litBucket < 15u)
                        {
                            bucketMask |= (1u << litBucket);
                        }
                    }
                    else
                    {
                        // Combined 21-bucket Stage 2 layout:
                        //   buckets 0..5  = Prepass_Late (CANDIDATE_RETEST disoccluded draws)
                        //   buckets 6..20 = Lit_Indirect (both disoccluded CANDIDATE_RETEST and surviving PREPASS_EARLY)
                        if (visState == kVisStateCandidateRetest && prepassBucket < 6u)
                        {
                            bucketMask |= (1u << prepassBucket);
                        }
                        if (litBucket < 15u)
                        {
                            bucketMask |= (1u << (6u + litBucket));
                        }
                    }
                }
            }
        }
    }

    uint extraInstStage2 = 0u;
    coalesceGroupStaticInstances(
        tid, bucketMask, staticInstEligible, effFirstIndex, effIndexCount, effBaseVertex, drawPktIdxForInst, extraInstStage2);
    if (drawIdx < uDrawCount)
    {
        uVisFlagsOut.Store(drawIdx * 4u, bucketMask | ((extraInstStage2 & 0xFu) << 24u) | (visState << 28u));
    }

    writeGroupBucketCounts(tid, gid.x, bucketMask);
}
)") + std::string(R"(
groupshared uint sPrefixScan[256];

[numthreads(256, 1, 1)]
void CSBucketPrefixScanMain(uint3 gtid : SV_GroupThreadID)
{
    const uint tid = gtid.x;
    const uint numGroups = (uDrawCount + 63u) >> 6u;
    const uint activeBuckets = min(uBucketCountAndBase & 0xFFFFu, kMaxActiveBuckets);
    const uint firstBucketSlotBase = (uBucketCountAndBase >> 16u);
    const uint effMaxDraws = (uMaxDrawsPerBucket != 0u) ? uMaxDrawsPerBucket : max(uDrawCount, 1u);

    for (uint b = 0u; b < activeBuckets; ++b)
    {
        uint runningTotal = 0u;
        for (uint gBase = 0u; gBase < numGroups; gBase += 256u)
        {
            const uint gIdx = gBase + tid;
            // R103: Explicit [branch] avoids HLSL ternary speculative OOB ByteAddressBuffer loads
            // under RS 1.1 static descriptors (caught live by RTX 4080 D3D12 GBV id=1005).
            uint val = 0u;
            [branch]
            if (gIdx < numGroups)
            {
                val = tGroupCountsIn.Load((gIdx * kMaxActiveBuckets + b) * 4u);
            }
#if (__SHADER_TARGET_MAJOR >= 6) && !defined(FIREDODO_DISABLE_WAVE_INTRINSICS)
            // Round 62 (ARCH D): SM 6.6 wave-intrinsic prefix scan (18 barriers -> 3 barriers/chunk,
            // portable across any wave width 4..128 and bit-identical to Hillis-Steele).
            const uint laneCount = WaveGetLaneCount();
            const uint laneIdx = WaveGetLaneIndex();
            const uint waveIdx = tid / laneCount;
            const uint numWaves = (256u + laneCount - 1u) / laneCount;
            const uint waveExcl = WavePrefixSum(val);
            const uint waveTotal = WaveActiveSum(val);
            if (laneIdx == 0u)
            {
                sPrefixScan[waveIdx] = waveTotal;
            }
            GroupMemoryBarrierWithGroupSync();

            if (numWaves <= laneCount)
            {
                if (waveIdx == 0u)
                {
                    const uint wVal = (laneIdx < numWaves) ? sPrefixScan[laneIdx] : 0u;
                    const uint wExcl = WavePrefixSum(wVal);
                    const uint wTot = WaveActiveSum(wVal);
                    if (laneIdx < numWaves)
                    {
                        sPrefixScan[laneIdx] = wExcl;
                    }
                    if (laneIdx == 0u)
                    {
                        sPrefixScan[numWaves] = wTot;
                    }
                }
            }
            else if (tid == 0u)
            {
                uint acc = 0u;
                for (uint w = 0u; w < numWaves; ++w)
                {
                    const uint wv = sPrefixScan[w];
                    sPrefixScan[w] = acc;
                    acc += wv;
                }
                sPrefixScan[numWaves] = acc;
            }
            GroupMemoryBarrierWithGroupSync();

            const uint exclOffset = runningTotal + sPrefixScan[waveIdx] + waveExcl;
            if (gIdx < numGroups)
            {
                uGroupCountsOrOffsetsOut.Store((gIdx * kMaxActiveBuckets + b) * 4u, exclOffset);
            }
            const uint chunkTotal = sPrefixScan[numWaves];
            GroupMemoryBarrierWithGroupSync();
            runningTotal += chunkTotal;
#else
            sPrefixScan[tid] = val;
            GroupMemoryBarrierWithGroupSync();

            [unroll]
            for (uint offset = 1u; offset < 256u; offset <<= 1u)
            {
                uint addend = 0u;
                if (tid >= offset)
                {
                    addend = sPrefixScan[tid - offset];
                }
                GroupMemoryBarrierWithGroupSync();
                sPrefixScan[tid] += addend;
                GroupMemoryBarrierWithGroupSync();
            }

            const uint exclOffset = runningTotal + sPrefixScan[tid] - val;
            if (gIdx < numGroups)
            {
                uGroupCountsOrOffsetsOut.Store((gIdx * kMaxActiveBuckets + b) * 4u, exclOffset);
            }
            const uint chunkTotal = sPrefixScan[255];
            GroupMemoryBarrierWithGroupSync();
            runningTotal += chunkTotal;
#endif
        }

        if (tid == 0u)
        {
            uOutBucketCounts.Store((firstBucketSlotBase + b) * 4u, min(runningTotal, effMaxDraws));
        }
    }
}

groupshared uint  sEmitThreadMask[64];
groupshared uint2 sEmitBucketBallot[24];

[numthreads(64, 1, 1)]
void CSEmitIndirectOrderedMain(
    uint3 dtid : SV_DispatchThreadID,
    uint3 gtid : SV_GroupThreadID,
    uint3 gid  : SV_GroupID)
{
    const uint drawIdx = dtid.x;
    const uint tid = gtid.x;
    const uint activeBuckets = min(uBucketCountAndBase & 0xFFFFu, kMaxActiveBuckets);
    const uint firstBucketSlotBase = (uBucketCountAndBase >> 16u);
    const uint effMaxDraws = (uMaxDrawsPerBucket != 0u) ? uMaxDrawsPerBucket : max(uDrawCount, 1u);

    uint visWord = 0u;
    [branch]
    if (drawIdx < uDrawCount)
    {
        visWord = tVisFlagsIn.Load(drawIdx * 4u);
    }
    const uint bucketMask = (visWord & ((1u << kMaxActiveBuckets) - 1u));
    sEmitThreadMask[tid] = bucketMask;
    GroupMemoryBarrierWithGroupSync();

    if (tid < activeBuckets)
    {
        uint lo = 0u;
        uint hi = 0u;
        [unroll]
        for (uint k = 0u; k < 32u; ++k)
        {
            lo |= (((sEmitThreadMask[k] >> tid) & 1u) << k);
            hi |= (((sEmitThreadMask[k + 32u] >> tid) & 1u) << k);
        }
        sEmitBucketBallot[tid] = uint2(lo, hi);
    }
    GroupMemoryBarrierWithGroupSync();

    if (bucketMask != 0u && drawIdx < uDrawCount)
    {
        uint slotIdx = drawIdx;
        [branch]
        if ((uCullModeFlags & 512u) != 0u)
        {
            slotIdx = gOrderedSceneSlots[drawIdx];
        }
        const FiredodoGpuCullBounds bnd = gCullBounds[slotIdx];
        uint effIndexCount = bnd.indexCount;
        uint effFirstIndex = bnd.firstIndex;
        int effBaseVertex = bnd.baseVertex;
        if (effIndexCount > 0u)
        {
            resolveGpuLodForDraw(bnd, effIndexCount, effFirstIndex, effBaseVertex);
        }
        if (effIndexCount > 0u)
        {
            uint rem = bucketMask;
            while (rem != 0u)
            {
                const uint b = firstbitlow(rem);
                rem &= (rem - 1u);
                if (b < activeBuckets)
                {
                    const uint2 ballot = sEmitBucketBallot[b];
                    uint localRank = 0u;
                    if (tid < 32u)
                    {
                        const uint loMask = (tid == 0u) ? 0u : ((1u << tid) - 1u);
                        localRank = countbits(ballot.x & loMask);
                    }
                    else
                    {
                        const uint hiBit = tid - 32u;
                        const uint hiMask = (hiBit == 0u) ? 0u : ((1u << hiBit) - 1u);
                        localRank = countbits(ballot.x) + countbits(ballot.y & hiMask);
                    }

                    const uint groupBase = tGroupCountsIn.Load((gid.x * kMaxActiveBuckets + b) * 4u);
                    const uint dstCmdIdx = groupBase + localRank;
                    if (dstCmdIdx < effMaxDraws)
                    {
                        const uint instCount = 1u + ((visWord >> 24u) & 0xFu);
                        const uint cmdByteOffset = ((firstBucketSlotBase + b) * effMaxDraws + dstCmdIdx) * 24u;
                        uOutIndirectArgs.Store4(
                            cmdByteOffset + 0u,
                            uint4(bnd.drawPacketIdx, effIndexCount, instCount, effFirstIndex));
                        uOutIndirectArgs.Store2(
                            cmdByteOffset + 16u,
                            uint2(asuint(effBaseVertex), 0u));
                    }
                }
            }
        }
    }
}
)");
    return kBindlessIndirectCullComputeHlsl.c_str();
}

const char* firedodoGetBindlessCsmIndirectComputeHlsl() noexcept
{
    // Wave C (Rank 2): GPU-driven Pass_ShadowCSM 3-stage ExecuteIndirect compute pipeline.
    // 32 buckets = 4 lanes x 4 cascades x 2 PSOs (Opaque=0, AlphaMask=1):
    //   lane 0 (buckets  0.. 7): StaticBaked            (arena 1, !effectiveDynamic -> Pass_ShadowCSM_StaticSlice)
    //   lane 1 (buckets  8..15): StaticEffectiveDynamic (arena 1,  effectiveDynamic -> moving sculpt/attachment overlay)
    //   lane 2 (buckets 16..23): DynamicArena           (arena 0 -> Pass_ShadowCSM overlay)
    //   lane 3 (buckets 24..31): GpuSkinnedArena        (arena 2 -> Pass_ShadowCSM overlay)
    //   bucketIndex(lane, ci, psoKind) = lane * 8u + ci * 2u + psoKind
    //
    // Strict per-entry SRV/UAV isolation (0 D3D12 Debug Layer barrier conflicts):
    //   - CS_CsmClassify        : reads t0 (gCsmCullBounds); writes u0 (uCsmDrawMasksOut), u1 (uCsmGroupDataOut = groupCounts)
    //   - CS_CsmBucketPrefixScan: reads t2 (tCsmGroupDataIn = groupCounts); writes u1 (uCsmGroupDataOut = groupOffsets),
    //                             u2 (uCsmOutBucketCounts), u3 (uCsmOutIndirectArgsOrMeta = bucketMeta)
    //   - CS_CsmEmitArgs        : reads t0 (gCsmCullBounds), t1 (tCsmDrawMasksIn), t2 (tCsmGroupDataIn = groupOffsets);
    //                             writes u3 (uCsmOutIndirectArgsOrMeta = indirectArgs)
    static const std::string kBindlessCsmIndirectComputeHlsl = std::string(R"(
cbuffer CsmClassifyCB : register(b0)
{
    float4 uCsmVpRows[16];            // cascade ci: rows [ci*4 + 0 .. ci*4 + 3] (row0=X, row1=Y, row2=Z, row3=W)
    float4 uCsmProjScales;            // [0..3]: sqrt(cm[0]^2 + cm[1]^2 + cm[2]^2)
    float4 uMinCasterDims;            // [0..3]: {0.08,0.20,0.50,1.00} normal vs {0.18,0.30,1.00,1.50} denseClub
    float  uOuterInvShadowProjScale;  // (uCsmProjScales.w > 1e-6) ? 1.0 / uCsmProjScales.w : 0.0
    uint   uDrawCount;
    uint   uMaxDrawsPerBucket;
    uint   uFlags;                    // bit0=denseClub, bit1=staticReady, bit2=dynReady, bit3=skinnedReady, bit4=allowAlphaMask
    uint   uActiveStaticCascadeMask;  // 4-bit mask of active static-baked cascades
    uint   uActiveDynamicCascadeMask; // 4-bit mask of active dynamic-overlay cascades
    uint   uNumGroups;                // (uDrawCount + 63u) >> 6u
    uint   uPad0;
    float3 uCsmCameraOriginWorld;     // padTail[0..2]
    float  uCsmLodFactor;             // padTail[3]
    uint   uCsmPersistentFlags;       // padTail[4]: bit0=worldSpaceAndLod
    uint3  uCsmPadTail0;              // padTail[5..7]
};

struct FiredodoGpuCullBounds
{
    float3 minCamRel;
    uint   indexCount;
    float3 maxCamRel;
    uint   firstIndex;
    float3 prevDeltaCamRel;
    float  prevExtentPad;
    int    baseVertex;
    uint   drawPacketIdx;
    uint   packedBuckets;
    uint   cullFlags;
};

struct FiredodoGpuLodEntry
{
    uint4 lodFirstIndex;
    uint4 lodIndexCount;
    int4  lodBaseVertex;
    float lodRadius;
    uint  availLodMask;
    uint  sceneFlags;
    uint  pad0;
};

StructuredBuffer<FiredodoGpuCullBounds> gCsmCullBounds            : register(t0);
ByteAddressBuffer                       tCsmDrawMasksIn           : register(t1);
ByteAddressBuffer                       tCsmGroupDataIn           : register(t2);
StructuredBuffer<FiredodoGpuLodEntry>   gCsmLodTable              : register(t3);

RWByteAddressBuffer                     uCsmDrawMasksOut          : register(u0);
RWByteAddressBuffer                     uCsmGroupDataOut          : register(u1);
RWByteAddressBuffer                     uCsmOutBucketCounts       : register(u2);
RWByteAddressBuffer                     uCsmOutIndirectArgsOrMeta : register(u3);

static const uint kCsmBucketCount                 = 32u;
static const uint kCullFlagShadowEligible         = 128u;   // 1u << 7u
static const uint kCullFlagShadowAlphaMask        = 256u;   // 1u << 8u
static const uint kCullFlagShadowEffectiveDynamic = 512u;   // 1u << 9u
static const uint kCullFlagShadowRigged           = 1024u;  // 1u << 10u
static const uint kCullFlagShadowSelfOrNear3D     = 2048u;  // 1u << 11u
static const uint kCullFlagShadowHasLocalCenter   = 4096u;  // 1u << 12u
static const uint kCullFlagShadowHasFiniteBounds  = 8192u;  // 1u << 13u
static const uint kCullFlagShadowArenaShift       = 14u;

FiredodoGpuCullBounds toCsmCamRelBounds(FiredodoGpuCullBounds b)
{
    if ((uCsmPersistentFlags & 1u) != 0u && (b.cullFlags & kCullFlagShadowHasFiniteBounds) != 0u)
    {
        b.minCamRel -= uCsmCameraOriginWorld;
        b.maxCamRel -= uCsmCameraOriginWorld;
    }
    return b;
}

uint resolveCsmGpuLodForDraw(
    FiredodoGpuCullBounds rawWorldOrCamBounds,
    out uint outIndexCount,
    out uint outFirstIndex,
    out int outBaseVertex)
{
    outIndexCount = rawWorldOrCamBounds.indexCount;
    outFirstIndex = rawWorldOrCamBounds.firstIndex;
    outBaseVertex = rawWorldOrCamBounds.baseVertex;
    if ((uCsmPersistentFlags & 1u) != 0u && (rawWorldOrCamBounds.cullFlags & kCullFlagShadowAlphaMask) == 0u)
    {
        const FiredodoGpuLodEntry shLod = gCsmLodTable[rawWorldOrCamBounds.drawPacketIdx];
        if ((shLod.sceneFlags & 2u) != 0u && (shLod.sceneFlags & 1u) == 0u && shLod.lodIndexCount[0] >= 3u)
        {
            outIndexCount = shLod.lodIndexCount[0];
            outFirstIndex = shLod.lodFirstIndex[0];
            return 0u;
        }
    }
    if ((uCsmPersistentFlags & 1u) == 0u || (rawWorldOrCamBounds.cullFlags & kCullFlagShadowHasFiniteBounds) == 0u)
    {
        return 0u;
    }
    const FiredodoGpuLodEntry lodEntry = gCsmLodTable[rawWorldOrCamBounds.drawPacketIdx];
    if ((lodEntry.sceneFlags & 1u) == 0u)
    {
        return 0u;
    }
    const float3 camRelCenter = 0.5f * (rawWorldOrCamBounds.minCamRel + rawWorldOrCamBounds.maxCamRel) - uCsmCameraOriginWorld;
    const float3 aabbNearest = clamp(uCsmCameraOriginWorld, rawWorldOrCamBounds.minCamRel, rawWorldOrCamBounds.maxCamRel);
    const float aabbSurfDist = length(aabbNearest - uCsmCameraOriginWorld);
    const float camDist = (aabbSurfDist <= 4.0f)
        ? aabbSurfDist
        : min(length(camRelCenter), aabbSurfDist + max(lodEntry.lodRadius * 0.5f, 1.0f));
    float effDist = max(camDist, 0.01f);
    const float rampDist = max(uCsmLodFactor * 2.0f, 0.01f);
    if (effDist < rampDist)
    {
        const float r = effDist / rampDist;
        effDist = r * r * rampDist;
    }
    effDist *= 1.04719755f; // Match LLVOVolume::calcLOD() F_PI / 3.0f
    const float tanAngle = (uCsmLodFactor * lodEntry.lodRadius) / max(effDist, 0.01f);
    uint targetLod = 3u;
    if (tanAngle <= 0.03f)
    {
        targetLod = 0u;
    }
    else if (tanAngle <= 0.06f)
    {
        targetLod = 1u;
    }
    else if (tanAngle <= 0.24f)
    {
        targetLod = 2u;
    }
    const uint avail = lodEntry.availLodMask & 15u;
    uint chosenLod = targetLod;
    bool found = (avail == 0u) || ((avail & (1u << targetLod)) != 0u);
    [unroll]
    for (uint d = 1u; d <= 3u; ++d)
    {
        if (!found && targetLod + d <= 3u && (avail & (1u << (targetLod + d))) != 0u)
        {
            chosenLod = targetLod + d;
            found = true;
        }
        if (!found && targetLod >= d && (avail & (1u << (targetLod - d))) != 0u)
        {
            chosenLod = targetLod - d;
            found = true;
        }
    }
    const uint ic = lodEntry.lodIndexCount[chosenLod];
    if (ic >= 3u)
    {
        outIndexCount = ic;
        outFirstIndex = lodEntry.lodFirstIndex[chosenLod];
        outBaseVertex = lodEntry.lodBaseVertex[chosenLod];
    }
    return chosenLod;
}

uint classifyCsmDrawBuckets(FiredodoGpuCullBounds b)
{
    uint bucketMask = 0u;
    const bool isAlphaMask     = (b.cullFlags & kCullFlagShadowAlphaMask) != 0u;
    const bool isEffDynamic    = (b.cullFlags & kCullFlagShadowEffectiveDynamic) != 0u;
    const bool isRigged        = (b.cullFlags & kCullFlagShadowRigged) != 0u;
    const bool isSelfOrNear3D  = (b.cullFlags & kCullFlagShadowSelfOrNear3D) != 0u;
    const bool hasLocalCenter  = (b.cullFlags & kCullFlagShadowHasLocalCenter) != 0u;
    const bool hasShadowBounds = (b.cullFlags & kCullFlagShadowHasFiniteBounds) != 0u;
    const uint actualArena     = (b.cullFlags >> kCullFlagShadowArenaShift) & 3u;
    const bool denseClub       = (uFlags & 1u) != 0u;

    uint lane = 2u; // DynamicArena (arena 0)
    if (actualArena == 2u)
    {
        lane = 3u; // GpuSkinnedArena
    }
    else if (actualArena == 1u)
    {
        lane = isEffDynamic ? 1u : 0u; // StaticEffectiveDynamic vs StaticBaked
    }

    const uint activeLaneCascadeMask = (lane == 0u) ? uActiveStaticCascadeMask : uActiveDynamicCascadeMask;
    bool alive =
        (b.indexCount >= 3u) &&
        ((b.cullFlags & kCullFlagShadowEligible) != 0u) &&
        (!isAlphaMask || ((uFlags & 16u) != 0u)) &&
        ((actualArena != 1u) || ((uFlags & 2u) != 0u)) &&
        ((actualArena != 0u) || ((uFlags & 4u) != 0u)) &&
        ((actualArena != 2u) || ((uFlags & 8u) != 0u)) &&
        (activeLaneCascadeMask != 0u);

    uint csmMask = 0u;
    float maxHalf = 0.0f;

    if (alive && !hasShadowBounds)
    {
        // Unbounded non-static non-rigged draw: matches CPU computeDrawCsmCascadeMaskLocal (0x0F).
        csmMask = 0x0Fu & activeLaneCascadeMask;
    }
    else if (alive)
    {
        alive = all(isfinite(b.minCamRel)) && all(isfinite(b.maxCamRel));
        const float3 center  = 0.5f * (b.minCamRel + b.maxCamRel);
        const float3 halfExt = max(0.5f * (b.maxCamRel - b.minCamRel), float3(0.0f, 0.0f, 0.0f));
        const float  distSq  = dot(center, center);
        maxHalf = max(halfExt.x, max(halfExt.y, halfExt.z));

        // 1. Rigged shadow caster distance culling (matches isShadowCasterEligibleLocal)
        if (alive && isRigged)
        {
            const float maxRiggedDistSq = denseClub
                ? (isAlphaMask ? 81.0f : 324.0f)
                : ((isAlphaMask && isSelfOrNear3D) ? 144.0f : 784.0f);
            if (center.z > 140.0f || center.z < -80.0f || distSq > maxRiggedDistSq)
            {
                alive = false;
            }
        }

        // 2. Oversized mega-enclosure / sky-dome & minimum caster extent checks
        if (alive &&
            ((halfExt.x > 96.0f && halfExt.y > 96.0f && halfExt.z > 48.0f) ||
             max(halfExt.x, halfExt.y) > 144.0f ||
             maxHalf < (denseClub ? 0.09f : 0.08f) ||
             (denseClub && isRigged && hasLocalCenter && maxHalf < 0.11f)))
        {
            alive = false;
        }

        // 3. Outer CSM Z/distance check, flat alpha-mask rug cull, and outer cascade XY reach check
        const float4 center4 = float4(center, 1.0f);
        if (alive)
        {
            if (actualArena == 1u && !isRigged)
            {
                const float clipZ = dot(uCsmVpRows[14], center4);
                if (clipZ < -0.15f || clipZ > 1.15f)
                {
                    alive = false;
                }
            }
            else if (center.z > 260.0f || center.z < -220.0f || distSq > (265.0f * 265.0f))
            {
                alive = false;
            }
        }

        if (alive && isAlphaMask && !isSelfOrNear3D &&
            halfExt.z < 0.55f && min(halfExt.x, halfExt.y) > 4.0f &&
            max(halfExt.x, halfExt.y) > (halfExt.z * 8.0f))
        {
            alive = false;
        }

        if (alive)
        {
            const float outerClipX = dot(uCsmVpRows[12], center4);
            const float outerClipY = dot(uCsmVpRows[13], center4);
            const float absClipMax = max(abs(outerClipX), abs(outerClipY));
            if (absClipMax > 1.15f)
            {
                const float minReqRad = (absClipMax - 1.15f) * uOuterInvShadowProjScale - 3.5f;
                if (minReqRad > 0.0f && dot(halfExt, halfExt) < (minReqRad * minReqRad))
                {
                    alive = false;
                }
            }
        }

        // 4. Per-cascade frustum + minimum dimension check (matches computeDrawCsmCascadeMaskLocal)
        if (alive)
        {
            // R79 (B1): Allow rigged avatars into C0+C1 in dense clubs (size-gated in C1 below)
            // so avatar shadows do not drop out beyond 6.8m when PCSS is active.
            const uint maxCascade = isRigged ? 2u : 4u;
            const float maxAxisDimMeters = 2.0f * maxHalf;
            const float boundRad = sqrt(dot(halfExt, halfExt)) + 1.5f;
            const float projScales[4] = {
                uCsmProjScales.x, uCsmProjScales.y, uCsmProjScales.z, uCsmProjScales.w
            };
            const float minDims[4] = {
                uMinCasterDims.x, uMinCasterDims.y, uMinCasterDims.z, uMinCasterDims.w
            };

            [unroll]
            for (uint ci = 0u; ci < 4u; ++ci)
            {
                if (ci < maxCascade &&
                    (activeLaneCascadeMask & (1u << ci)) != 0u &&
                    maxAxisDimMeters >= minDims[ci])
                {
                    const float clipX = dot(uCsmVpRows[ci * 4u + 0u], center4);
                    const float clipY = dot(uCsmVpRows[ci * 4u + 1u], center4);
                    const float maxClipNdc = 1.04f + boundRad * projScales[ci];
                    if (abs(clipX) <= maxClipNdc && abs(clipY) <= maxClipNdc)
                    {
                        csmMask |= (1u << ci);
                    }
                }
            }
        }
    }

    // 5. Dynamic / GPU-skinned per-cascade culling (matches firedodoShouldCullDynamicCsmDraw)
    if (alive && lane != 0u && csmMask != 0u)
    {
        if (actualArena == 2u)
        {
            csmMask &= 3u;
            const float riggedC1MinDim = denseClub ? 0.45f : 0.15f;
            if (hasLocalCenter && (maxHalf * 2.0f) < riggedC1MinDim)
            {
                csmMask &= ~2u;
            }
        }
        else if (actualArena == 0u && hasLocalCenter && maxHalf > 0.0f)
        {
            const float fullDim = maxHalf * 2.0f;
            if (fullDim < 0.20f) csmMask &= ~2u;
            if (fullDim < (denseClub ? 1.00f : 0.50f)) csmMask &= ~4u;
            if (fullDim < (denseClub ? 1.50f : 1.00f)) csmMask &= ~8u;
        }
    }

    csmMask = alive ? (csmMask & activeLaneCascadeMask) : 0u;
    if (csmMask != 0u)
    {
        const uint psoKind = isAlphaMask ? 1u : 0u;
        [unroll]
        for (uint ci = 0u; ci < 4u; ++ci)
        {
            if ((csmMask & (1u << ci)) != 0u)
            {
                const uint bIdx = (lane * 8u) + (ci * 2u) + psoKind;
                bucketMask |= (1u << bIdx);
            }
        }
    }
    return bucketMask;
}
)") + std::string(R"(
groupshared uint sCsmClassifyMask[64];
groupshared uint sCsmClassifyWaveOr[16];
groupshared uint sCsmInstMask[64];
groupshared uint sCsmInstFirstIdx[64];
groupshared uint sCsmInstIdxCnt[64];
groupshared int  sCsmInstBaseVert[64];
groupshared uint sCsmInstPktIdx[64];

// Round 58 (Gap G12/G14): coalesce consecutive visible static CSM draws (lanes 0/1: bits 0..15)
// sharing identical (bucketMask, effFirstIndex, effIndexCount, effBaseVertex) and contiguous
// drawPacketIdx into instanced runs of up to 16 instances. Packed in disjoint bits 16..19 of
// uCsmDrawMasksOut (never overlaps dynamic/skinned lanes 2/3 in bits 16..31).
void coalesceCsmGroupStaticInstances(
    uint tid,
    inout uint ioBucketMask,
    uint effFirstIndex,
    uint effIndexCount,
    int  effBaseVertex,
    uint drawPacketIdx,
    out uint outExtraInst)
{
    outExtraInst = 0u;
    if ((uFlags & 32u) == 0u)
    {
        return;
    }
    const bool elig = ((ioBucketMask & 0x0000FFFFu) != 0u) && ((ioBucketMask & 0xFFFF0000u) == 0u) && (effIndexCount > 0u);
    sCsmInstMask[tid]     = elig ? ioBucketMask : 0u;
    sCsmInstFirstIdx[tid] = effFirstIndex;
    sCsmInstIdxCnt[tid]   = effIndexCount;
    sCsmInstBaseVert[tid] = effBaseVertex;
    sCsmInstPktIdx[tid]   = drawPacketIdx;
    GroupMemoryBarrierWithGroupSync();

    if (!elig)
    {
        return;
    }

    uint chainStart = tid;
    [loop]
    while (chainStart > 0u)
    {
        const uint prev = chainStart - 1u;
        if (sCsmInstMask[prev] == ioBucketMask &&
            sCsmInstFirstIdx[prev] == effFirstIndex &&
            sCsmInstIdxCnt[prev] == effIndexCount &&
            sCsmInstBaseVert[prev] == effBaseVertex &&
            (sCsmInstPktIdx[prev] + (tid - prev)) == drawPacketIdx)
        {
            chainStart = prev;
        }
        else
        {
            break;
        }
    }

    const uint posInChain = tid - chainStart;
    if ((posInChain & 15u) != 0u)
    {
        ioBucketMask = 0u;
        outExtraInst = 0u;
        return;
    }

    uint runLen = 1u;
    [loop]
    while (runLen < 16u && (tid + runLen) < 64u)
    {
        const uint nxt = tid + runLen;
        if (sCsmInstMask[nxt] == ioBucketMask &&
            sCsmInstFirstIdx[nxt] == effFirstIndex &&
            sCsmInstIdxCnt[nxt] == effIndexCount &&
            sCsmInstBaseVert[nxt] == effBaseVertex &&
            sCsmInstPktIdx[nxt] == (drawPacketIdx + runLen))
        {
            ++runLen;
        }
        else
        {
            break;
        }
    }
    outExtraInst = runLen - 1u;
}

[numthreads(64, 1, 1)]
void CS_CsmClassify(
    uint3 dtid : SV_DispatchThreadID,
    uint3 gtid : SV_GroupThreadID,
    uint3 gid  : SV_GroupID)
{
    const uint drawIdx = dtid.x;
    const uint tid = gtid.x;
    uint bucketMask = 0u;
    uint effFirstIndex = 0u;
    uint effIndexCount = 0u;
    int  effBaseVertex = 0;
    uint drawPktIdxForInst = 0u;

    if (drawIdx < uDrawCount)
    {
        const FiredodoGpuCullBounds bRaw = gCsmCullBounds[drawIdx];
        FiredodoGpuCullBounds b = toCsmCamRelBounds(bRaw);
        effIndexCount = b.indexCount;
        effFirstIndex = b.firstIndex;
        effBaseVertex = b.baseVertex;
        drawPktIdxForInst = b.drawPacketIdx;
        if (effIndexCount > 0u)
        {
            resolveCsmGpuLodForDraw(bRaw, effIndexCount, effFirstIndex, effBaseVertex);
            b.indexCount = effIndexCount;
        }
        bucketMask = classifyCsmDrawBuckets(b);
    }

    uint extraCsmInst = 0u;
    coalesceCsmGroupStaticInstances(
        tid, bucketMask, effFirstIndex, effIndexCount, effBaseVertex, drawPktIdxForInst, extraCsmInst);

    if (drawIdx < uDrawCount)
    {
        const uint storedWord = ((bucketMask & 0x0000FFFFu) != 0u)
            ? ((bucketMask & 0x0000FFFFu) | ((extraCsmInst & 0xFu) << 16u))
            : bucketMask;
        uCsmDrawMasksOut.Store(drawIdx * 4u, storedWord);
    }

    sCsmClassifyMask[tid] = bucketMask;
#if (__SHADER_TARGET_MAJOR >= 6) && !defined(FIREDODO_DISABLE_WAVE_INTRINSICS)
    const uint csmLaneCount = WaveGetLaneCount();
    const uint csmWaveIdx = tid / csmLaneCount;
    const uint csmNumWaves = (64u + csmLaneCount - 1u) / csmLaneCount;
    const uint csmWaveOr = WaveActiveBitOr(bucketMask);
    if (WaveIsFirstLane())
    {
        sCsmClassifyWaveOr[csmWaveIdx] = csmWaveOr;
    }
#endif
    GroupMemoryBarrierWithGroupSync();

    if (tid < kCsmBucketCount)
    {
#if (__SHADER_TARGET_MAJOR >= 6) && !defined(FIREDODO_DISABLE_WAVE_INTRINSICS)
        uint csmGroupOr = 0u;
        for (uint w = 0u; w < csmNumWaves; ++w)
        {
            csmGroupOr |= sCsmClassifyWaveOr[w];
        }
        if (((csmGroupOr >> tid) & 1u) == 0u)
        {
            uCsmGroupDataOut.Store((gid.x * kCsmBucketCount + tid) * 4u, 0u);
            return;
        }
#endif
        uint lo = 0u;
        uint hi = 0u;
        [unroll]
        for (uint k = 0u; k < 32u; ++k)
        {
            lo |= (((sCsmClassifyMask[k] >> tid) & 1u) << k);
            hi |= (((sCsmClassifyMask[k + 32u] >> tid) & 1u) << k);
        }
        const uint totalInGroup = countbits(lo) + countbits(hi);
        uCsmGroupDataOut.Store((gid.x * kCsmBucketCount + tid) * 4u, totalInGroup);
    }
}
)") + std::string(R"(
groupshared uint sCsmPrefixScan[256];

[numthreads(256, 1, 1)]
void CS_CsmBucketPrefixScan(
    uint3 gtid : SV_GroupThreadID,
    uint3 gid  : SV_GroupID)
{
    const uint b = gid.x;
    if (b >= kCsmBucketCount)
    {
        return;
    }

    const uint tid = gtid.x;
    const uint numGroups = (uNumGroups != 0u) ? uNumGroups : ((uDrawCount + 63u) >> 6u);
    const uint effMaxDraws = (uMaxDrawsPerBucket != 0u) ? uMaxDrawsPerBucket : max(uDrawCount, 1u);

    uint runningTotal = 0u;
    for (uint gBase = 0u; gBase < numGroups; gBase += 256u)
    {
        const uint gIdx = gBase + tid;
        // R103: Explicit [branch] avoids HLSL ternary speculative OOB ByteAddressBuffer loads
        // under RS 1.1 static descriptors (caught live by RTX 4080 D3D12 GBV id=1005).
        uint val = 0u;
        [branch]
        if (gIdx < numGroups)
        {
            val = tCsmGroupDataIn.Load((gIdx * kCsmBucketCount + b) * 4u);
        }
#if (__SHADER_TARGET_MAJOR >= 6) && !defined(FIREDODO_DISABLE_WAVE_INTRINSICS)
        // Round 62 (ARCH D): SM 6.6 wave-intrinsic CSM prefix scan (18 barriers -> 3 barriers/chunk).
        const uint laneCount = WaveGetLaneCount();
        const uint laneIdx = WaveGetLaneIndex();
        const uint waveIdx = tid / laneCount;
        const uint numWaves = (256u + laneCount - 1u) / laneCount;
        const uint waveExcl = WavePrefixSum(val);
        const uint waveTotal = WaveActiveSum(val);
        if (laneIdx == 0u)
        {
            sCsmPrefixScan[waveIdx] = waveTotal;
        }
        GroupMemoryBarrierWithGroupSync();

        if (numWaves <= laneCount)
        {
            if (waveIdx == 0u)
            {
                const uint wVal = (laneIdx < numWaves) ? sCsmPrefixScan[laneIdx] : 0u;
                const uint wExcl = WavePrefixSum(wVal);
                const uint wTot = WaveActiveSum(wVal);
                if (laneIdx < numWaves)
                {
                    sCsmPrefixScan[laneIdx] = wExcl;
                }
                if (laneIdx == 0u)
                {
                    sCsmPrefixScan[numWaves] = wTot;
                }
            }
        }
        else if (tid == 0u)
        {
            uint acc = 0u;
            for (uint w = 0u; w < numWaves; ++w)
            {
                const uint wv = sCsmPrefixScan[w];
                sCsmPrefixScan[w] = acc;
                acc += wv;
            }
            sCsmPrefixScan[numWaves] = acc;
        }
        GroupMemoryBarrierWithGroupSync();

        const uint exclOffset = runningTotal + sCsmPrefixScan[waveIdx] + waveExcl;
        if (gIdx < numGroups)
        {
            uCsmGroupDataOut.Store((gIdx * kCsmBucketCount + b) * 4u, exclOffset);
        }
        const uint chunkTotal = sCsmPrefixScan[numWaves];
        GroupMemoryBarrierWithGroupSync();
        runningTotal += chunkTotal;
#else
        sCsmPrefixScan[tid] = val;
        GroupMemoryBarrierWithGroupSync();

        [unroll]
        for (uint offset = 1u; offset < 256u; offset <<= 1u)
        {
            uint addend = 0u;
            if (tid >= offset)
            {
                addend = sCsmPrefixScan[tid - offset];
            }
            GroupMemoryBarrierWithGroupSync();
            sCsmPrefixScan[tid] += addend;
            GroupMemoryBarrierWithGroupSync();
        }

        const uint exclOffset = runningTotal + sCsmPrefixScan[tid] - val;
        if (gIdx < numGroups)
        {
            uCsmGroupDataOut.Store((gIdx * kCsmBucketCount + b) * 4u, exclOffset);
        }
        const uint chunkTotal = sCsmPrefixScan[255];
        GroupMemoryBarrierWithGroupSync();
        runningTotal += chunkTotal;
#endif
    }

    if (tid == 0u)
    {
        const uint clampedCount = min(runningTotal, effMaxDraws);
        const uint argByteOffset = b * effMaxDraws * 24u;
        const uint overflowFlag = (runningTotal > effMaxDraws) ? 1u : 0u;
        uCsmOutBucketCounts.Store(b * 4u, clampedCount);
        uCsmOutIndirectArgsOrMeta.Store4(
            b * 16u,
            uint4(runningTotal, clampedCount, argByteOffset, overflowFlag));
    }
}

groupshared uint  sCsmEmitThreadMask[64];
groupshared uint2 sCsmEmitBucketBallot[32];

[numthreads(64, 1, 1)]
void CS_CsmEmitArgs(
    uint3 dtid : SV_DispatchThreadID,
    uint3 gtid : SV_GroupThreadID,
    uint3 gid  : SV_GroupID)
{
    const uint drawIdx = dtid.x;
    const uint tid = gtid.x;
    const uint effMaxDraws = (uMaxDrawsPerBucket != 0u) ? uMaxDrawsPerBucket : max(uDrawCount, 1u);

    uint rawMaskWord = 0u;
    [branch]
    if (drawIdx < uDrawCount)
    {
        rawMaskWord = tCsmDrawMasksIn.Load(drawIdx * 4u);
    }
    const bool isStaticLaneWord = ((rawMaskWord & 0x0000FFFFu) != 0u);
    const uint bucketMask = isStaticLaneWord ? (rawMaskWord & 0x0000FFFFu) : rawMaskWord;
    const uint csmInstCount = isStaticLaneWord ? (1u + ((rawMaskWord >> 16u) & 0xFu)) : 1u;
    sCsmEmitThreadMask[tid] = bucketMask;
    GroupMemoryBarrierWithGroupSync();

    if (tid < kCsmBucketCount)
    {
        uint lo = 0u;
        uint hi = 0u;
        [unroll]
        for (uint k = 0u; k < 32u; ++k)
        {
            lo |= (((sCsmEmitThreadMask[k] >> tid) & 1u) << k);
            hi |= (((sCsmEmitThreadMask[k + 32u] >> tid) & 1u) << k);
        }
        sCsmEmitBucketBallot[tid] = uint2(lo, hi);
    }
    GroupMemoryBarrierWithGroupSync();

    if (bucketMask != 0u && drawIdx < uDrawCount)
    {
        const FiredodoGpuCullBounds bnd = gCsmCullBounds[drawIdx];
        uint effIndexCount = bnd.indexCount;
        uint effFirstIndex = bnd.firstIndex;
        int effBaseVertex = bnd.baseVertex;
        if (effIndexCount > 0u)
        {
            resolveCsmGpuLodForDraw(bnd, effIndexCount, effFirstIndex, effBaseVertex);
        }
        if (effIndexCount > 0u)
        {
            uint rem = bucketMask;
            while (rem != 0u)
            {
                const uint b = firstbitlow(rem);
                rem &= (rem - 1u);
                const uint2 ballot = sCsmEmitBucketBallot[b];
                uint localRank = 0u;
                if (tid < 32u)
                {
                    const uint loMask = (tid == 0u) ? 0u : ((1u << tid) - 1u);
                    localRank = countbits(ballot.x & loMask);
                }
                else
                {
                    const uint hiBit = tid - 32u;
                    const uint hiMask = (hiBit == 0u) ? 0u : ((1u << hiBit) - 1u);
                    localRank = countbits(ballot.x) + countbits(ballot.y & hiMask);
                }

                const uint groupBase = tCsmGroupDataIn.Load((gid.x * kCsmBucketCount + b) * 4u);
                const uint dstCmdIdx = groupBase + localRank;
                if (dstCmdIdx < effMaxDraws)
                {
                    const uint cmdByteOffset = (b * effMaxDraws + dstCmdIdx) * 24u;
                    uCsmOutIndirectArgsOrMeta.Store4(
                        cmdByteOffset + 0u,
                        uint4(bnd.drawPacketIdx, effIndexCount, csmInstCount, effFirstIndex));
                    uCsmOutIndirectArgsOrMeta.Store2(
                        cmdByteOffset + 16u,
                        uint2(asuint(effBaseVertex), 0u));
                }
            }
        }
    }
}
)");
    return kBindlessCsmIndirectComputeHlsl.c_str();
}

const char* firedodoGetBindlessClusterBuildComputeHlsl() noexcept
{
    static const char kBindlessClusterBuildComputeHlsl[] = R"(
cbuffer ClusterBuildCb : register(b0)
{
    float4 gViewRow0;
    float4 gViewRow1;
    float4 gViewRow2;
    float  gProjScaleX;
    float  gProjScaleY;
    float  gNearZ;
    float  gFarZ;
    uint   gLightCount;
    uint   gClusterX;
    uint   gClusterY;
    uint   gClusterZ;
    uint   gMaxIndices;
    uint   gPad0;
    uint   gPad1;
    uint   gPad2;
};

struct PunctualLightRaw
{
    float4 posCamRelAndRadius;
    float4 colorLinearAndFalloff;
    float4 spotDirAndCosCutoff;
    float4 projParams;
    row_major float4x4 worldCamRelToProjUvClip;
};

StructuredBuffer<PunctualLightRaw> gPunctualLights : register(t0);
RWStructuredBuffer<uint2>          uClusterGrid    : register(u0);
RWStructuredBuffer<uint>           uClusterIndices : register(u1);
RWStructuredBuffer<uint>           uClusterStats   : register(u2);

float sqDistPointAabb(float3 p, float3 bMin, float3 bMax)
{
    float3 d = max(bMin - p, max(p - bMax, 0.0f));
    return dot(d, d);
}

[numthreads(8, 8, 1)]
void CSClusterLightBuildMain(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= gClusterX || dtid.y >= gClusterY || dtid.z >= gClusterZ)
    {
        return;
    }
    const uint tx = dtid.x;
    const uint ty = dtid.y;
    const uint tz = dtid.z;
    const float invX = rcp(float(gClusterX));
    const float invY = rcp(float(gClusterY));
    const float padUvX = 1.0f / 64.0f;
    const float padUvY = 1.0f / 36.0f;
    const float u0 = saturate(float(tx) * invX - padUvX);
    const float u1 = saturate(float(tx + 1u) * invX + padUvX);
    const float v0 = saturate(float(ty) * invY - padUvY);
    const float v1 = saturate(float(ty + 1u) * invY + padUvY);

    const float ndcX0 = 2.0f * u0 - 1.0f;
    const float ndcX1 = 2.0f * u1 - 1.0f;
    const float ndcY0 = 1.0f - 2.0f * v1;
    const float ndcY1 = 1.0f - 2.0f * v0;

    const float nearZ = max(gNearZ, 0.01f);
    const float farZ = max(gFarZ, nearZ + 1.0f);
    const float ratio = farZ / nearZ;
    const float d0 = (tz == 0u) ? 0.0f : (nearZ * pow(ratio, float(tz) / float(gClusterZ)));
    const float d1 = (tz + 1u >= gClusterZ) ? max(farZ, 2048.0f) : (nearZ * pow(ratio, float(tz + 1u) / float(gClusterZ)));

    const float pxScale = max(gProjScaleX, 0.1f);
    const float pyScale = max(gProjScaleY, 0.1f);
    const float k0 = ndcX0 / pxScale;
    const float k1 = ndcX1 / pxScale;
    const float m0 = ndcY0 / pyScale;
    const float m1 = ndcY1 / pyScale;

    const float3 bMin = float3(min(k0 * d0, k0 * d1), min(m0 * d0, m0 * d1), -d1);
    const float3 bMax = float3(max(k1 * d0, k1 * d1), max(m1 * d0, m1 * d1), -d0);

    const float3 nL = normalize(float3( 1.0f,  0.0f,  k0));
    const float3 nR = normalize(float3(-1.0f,  0.0f, -k1));
    const float3 nB = normalize(float3( 0.0f,  1.0f,  m0));
    const float3 nT = normalize(float3( 0.0f, -1.0f, -m1));

    const uint count = min(gLightCount, 128u);
    uint localList[128];
    uint localCount = 0u;
    for (uint li = 0u; li < count; ++li)
    {
        const float4 posRad = gPunctualLights[li].posCamRelAndRadius;
        const float r = posRad.w;
        if (r <= 1e-4f)
        {
            continue;
        }
        const float3 cVs = float3(
            dot(gViewRow0.xyz, posRad.xyz),
            dot(gViewRow1.xyz, posRad.xyz),
            dot(gViewRow2.xyz, posRad.xyz));
        const float dLight = -cVs.z;
        if (dLight + r < d0 || dLight - r > d1)
        {
            continue;
        }
        if (sqDistPointAabb(cVs, bMin, bMax) > r * r)
        {
            continue;
        }
        if (dot(nL, cVs) < -r || dot(nR, cVs) < -r || dot(nB, cVs) < -r || dot(nT, cVs) < -r)
        {
            continue;
        }
        localList[localCount++] = li;
    }

    const uint clusterIdx = (tz * gClusterY + ty) * gClusterX + tx;
#if (__SHADER_TARGET_MAJOR >= 6) && !defined(FIREDODO_DISABLE_WAVE_INTRINSICS)
    // Round 62 (ARCH D): Wave-coalesced cluster light list allocation & stats (32x fewer global UAV atomics).
    const uint waveTotalLights = WaveActiveSum(localCount);
    const uint waveLightOffset = WavePrefixSum(localCount);
    uint waveWriteBase = 0u;
    if (waveTotalLights > 0u && WaveIsFirstLane())
    {
        InterlockedAdd(uClusterStats[0], waveTotalLights, waveWriteBase);
    }
    const uint writeOff = WaveReadLaneFirst(waveWriteBase) + waveLightOffset;
    const uint avail = (localCount > 0u && writeOff < gMaxIndices)
        ? min(localCount, gMaxIndices - writeOff)
        : 0u;
    for (uint i = 0u; i < avail; ++i)
    {
        uClusterIndices[writeOff + i] = localList[i];
    }
    uClusterGrid[clusterIdx] = (avail > 0u) ? uint2(writeOff, avail) : uint2(0u, 0u);

    const uint waveNonEmpty = WaveActiveCountBits(avail > 0u);
    const uint waveAvailSum = WaveActiveSum(avail);
    const uint waveAvailMax = WaveActiveMax(avail);
    if (waveNonEmpty > 0u && WaveIsFirstLane())
    {
        InterlockedAdd(uClusterStats[1], waveNonEmpty);
        InterlockedAdd(uClusterStats[2], waveAvailSum);
        InterlockedMax(uClusterStats[3], waveAvailMax);
    }
#else
    if (localCount > 0u)
    {
        uint writeOff = 0u;
        InterlockedAdd(uClusterStats[0], localCount, writeOff);
        const uint avail = (writeOff < gMaxIndices) ? min(localCount, gMaxIndices - writeOff) : 0u;
        for (uint i = 0u; i < avail; ++i)
        {
            uClusterIndices[writeOff + i] = localList[i];
        }
        uClusterGrid[clusterIdx] = uint2(writeOff, avail);
        if (avail > 0u)
        {
            InterlockedAdd(uClusterStats[1], 1u);
            InterlockedAdd(uClusterStats[2], avail);
            InterlockedMax(uClusterStats[3], avail);
        }
    }
    else
    {
        uClusterGrid[clusterIdx] = uint2(0u, 0u);
    }
#endif
}
)";
    return kBindlessClusterBuildComputeHlsl;
}
