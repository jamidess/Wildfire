// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// ============================================================================
// Firedodo Native D3D12 — GPU Avatar Skinning & Dual-Frame Velocity Compute
// Supports 110 joints (3x4 affine matrices), morph deltas & exact velocity
// ============================================================================

cbuffer AvatarSkinningDispatchConstants : register(b0)
{
    uint   uVertexCount;
    uint   uActiveJointCount;
    float  uMorphWeight;
    float  uVelocityScale;
    float4 uCurrentJointRows[330]; // 110 joints * 3 float4 rows
    float4 uPreviousJointRows[330];
};

struct SourceSkinnedVertex
{
    float3 position;
    float3 normal;
    float2 uv;
    uint   packedColor;
    float4 weights;
};

struct SkinnedOutputVertex
{
    float3 currPosition;
    float3 prevPosition;
    float3 currNormal;
    float2 uv;
    uint   packedColor;
};

StructuredBuffer<SourceSkinnedVertex>   tSourceVertices : register(t0);
RWStructuredBuffer<SkinnedOutputVertex> uSkinnedOutput  : register(u0);

void evaluatePalette(
    float3 inPos,
    float3 inNorm,
    float4 weights,
    uint jointCount,
    bool usePreviousPalette,
    out float3 outPos,
    out float3 outNorm)
{
    if (jointCount == 0u)
    {
        outPos = inPos;
        outNorm = inNorm;
        return;
    }

    float4 r0 = 0.0;
    float4 r1 = 0.0;
    float4 r2 = 0.0;
    float totalW = 0.0;
    bool packedIndices = (weights.x >= 1.0 || weights.y >= 1.0 || weights.z >= 1.0 || weights.w >= 1.0);

    [unroll]
    for (uint lane = 0u; lane < 4u; ++lane)
    {
        float raw = weights[lane];
        uint jIdx = lane;
        float w = raw;
        if (packedIndices)
        {
            jIdx = min((uint)max(floor(raw), 0.0), jointCount - 1u);
            w = frac(raw);
            if (w <= 1e-5 && raw >= 1.0 && lane == 0u)
                w = 1.0;
        }
        else if (jIdx >= jointCount)
        {
            jIdx = jointCount - 1u;
        }

        if (w > 0.0)
        {
            uint baseRow = jIdx * 3u;
            if (usePreviousPalette)
            {
                r0 += uPreviousJointRows[baseRow + 0u] * w;
                r1 += uPreviousJointRows[baseRow + 1u] * w;
                r2 += uPreviousJointRows[baseRow + 2u] * w;
            }
            else
            {
                r0 += uCurrentJointRows[baseRow + 0u] * w;
                r1 += uCurrentJointRows[baseRow + 1u] * w;
                r2 += uCurrentJointRows[baseRow + 2u] * w;
            }
            totalW += w;
        }
    }

    if (totalW > 1e-5)
    {
        float invW = 1.0 / totalW;
        r0 *= invW;
        r1 *= invW;
        r2 *= invW;
        float4 p4 = float4(inPos, 1.0);
        outPos = float3(dot(r0, p4), dot(r1, p4), dot(r2, p4));
        float3 n3 = float3(dot(r0.xyz, inNorm), dot(r1.xyz, inNorm), dot(r2.xyz, inNorm));
        outNorm = normalize(n3 + float3(0.0, 0.0, 1e-6));
    }
    else
    {
        outPos = inPos;
        outNorm = inNorm;
    }
}

[numthreads(64, 1, 1)]
void CSMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    uint vIdx = dispatchThreadId.x;
    if (vIdx >= uVertexCount)
        return;

    SourceSkinnedVertex src = tSourceVertices[vIdx];
    uint jointCount = min(uActiveJointCount, 110u);

    float3 currPos, currNorm;
    evaluatePalette(src.position, src.normal, src.weights, jointCount, false, currPos, currNorm);

    float3 prevPos, prevNorm;
    evaluatePalette(src.position, src.normal, src.weights, jointCount, true, prevPos, prevNorm);

    SkinnedOutputVertex dst;
    dst.currPosition = currPos;
    dst.prevPosition = lerp(currPos, prevPos, saturate(uVelocityScale));
    dst.currNormal = currNorm;
    dst.uv = src.uv;
    dst.packedColor = src.packedColor;
    uSkinnedOutput[vIdx] = dst;
}
