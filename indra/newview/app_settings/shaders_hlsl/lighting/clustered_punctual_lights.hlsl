// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// ============================================================================
// Firedodo Native D3D12 — 3D Clustered Punctual Lights (16 x 9 x 24 Frustum Grid)
// Evaluates up to 256 Point, Spot, and Projector Local Lights in a Single Pass
// ============================================================================

cbuffer ClusteredLightConstants : register(b0)
{
    row_major float4x4 uInvViewProjection;
    row_major float4x4 uViewMatrix;
    float4 uCameraOriginAndNear;   // xyz = cameraOrigin, w = nearClip
    float4 uScreenAndClusterZ;     // xy = invScreenSize, z = logClusterScale, w = logClusterBias
    uint4  uClusterGridDims;       // x = 16, y = 9, z = 24, w = activeLightCount
};

struct PunctualLightGPU
{
    float4 positionAndRadius;      // xyz = worldPos, w = invRadius
    float4 colorAndFalloff;        // rgb = linearRadiance, w = falloffExp
    float4 directionAndOuterCos;   // xyz = spotDir, w = cosOuterCone
    float4 innerCosAndProjectorId; // x = invCosConeDiff, y = projectorTexIndex, z = shadowBias, w = flags
};

StructuredBuffer<PunctualLightGPU> tPunctualLights    : register(t0);
StructuredBuffer<uint2>            tClusterLightGrid  : register(t1); // x = offset, y = count
StructuredBuffer<uint>             tClusterLightIndex : register(t2);
Texture2D<float4>                  tGBufferAlbedo     : register(t3);
Texture2D<float4>                  tGBufferNormal     : register(t4);
Texture2D<float>                   tSceneDepth        : register(t5);
RWTexture2D<float4>                uAccumSceneHdr     : register(u0);

float3 decodeOctahedralNormal(float2 enc)
{
    float2 f = enc * 2.0 - 1.0;
    float3 n = float3(f.x, f.y, 1.0 - abs(f.x) - abs(f.y));
    float t = saturate(-n.z);
    n.xy += float2(n.x >= 0.0 ? -t : t, n.y >= 0.0 ? -t : t);
    return normalize(n);
}

[numthreads(8, 8, 1)]
void CSMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    uint2 pixel = dispatchThreadId.xy;
    float2 uv = (float2(pixel) + 0.5) * uScreenAndClusterZ.xy;
    if (any(uv >= 1.0))
        return;

    float depth = tSceneDepth.Load(int3(pixel, 0));
    if (depth >= 0.999999)
        return;

    float4 rt0 = tGBufferAlbedo.Load(int3(pixel, 0));
    float4 rt1 = tGBufferNormal.Load(int3(pixel, 0));
    float3 albedo = rt0.rgb;
    float metallic = saturate(rt0.a);
    float3 N = decodeOctahedralNormal(rt1.xy);
    float roughness = clamp(rt1.z, 0.04, 1.0);

    float4 clipPos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), depth, 1.0);
    float4 worldPosH = mul(uInvViewProjection, clipPos);
    float3 worldPos = worldPosH.xyz / max(worldPosH.w, 1e-6);
    float3 viewPos = mul(uViewMatrix, float4(worldPos, 1.0)).xyz;
    float viewZ = max(-viewPos.z, uCameraOriginAndNear.w);

    uint clusterX = min((uint)(uv.x * float(uClusterGridDims.x)), uClusterGridDims.x - 1u);
    uint clusterY = min((uint)(uv.y * float(uClusterGridDims.y)), uClusterGridDims.y - 1u);
    uint clusterZ = min((uint)max(log2(viewZ) * uScreenAndClusterZ.z + uScreenAndClusterZ.w, 0.0), uClusterGridDims.z - 1u);
    uint clusterIdx = (clusterZ * uClusterGridDims.y + clusterY) * uClusterGridDims.x + clusterX;

    uint2 lightRange = tClusterLightGrid[clusterIdx];
    uint lightOffset = lightRange.x;
    uint lightCount = min(lightRange.y, 64u);

    float3 V = normalize(uCameraOriginAndNear.xyz - worldPos);
    float3 F0 = lerp(float3(0.04, 0.04, 0.04), albedo, metallic);
    float3 accumLight = 0.0;

    for (uint i = 0u; i < lightCount; ++i)
    {
        uint lightIdx = tClusterLightIndex[lightOffset + i];
        if (lightIdx >= uClusterGridDims.w)
            continue;

        PunctualLightGPU light = tPunctualLights[lightIdx];
        float3 toLight = light.positionAndRadius.xyz - worldPos;
        float distSq = dot(toLight, toLight);
        float dist = sqrt(max(distSq, 1e-6));
        float3 L = toLight / dist;

        float normDist = saturate(dist * light.positionAndRadius.w);
        float windowAtten = saturate(1.0 - normDist * normDist * normDist * normDist);
        windowAtten = (windowAtten * windowAtten) / (distSq + 0.25);

        float spotAtten = 1.0;
        if (light.directionAndOuterCos.w > -0.99)
        {
            float cosAngle = dot(-L, normalize(light.directionAndOuterCos.xyz));
            spotAtten = saturate((cosAngle - light.directionAndOuterCos.w) * light.innerCosAndProjectorId.x);
            spotAtten *= spotAtten;
        }

        float NdotL = saturate(dot(N, L));
        if (NdotL > 0.0 && windowAtten * spotAtten > 1e-5)
        {
            float3 H = normalize(V + L);
            float NdotH = saturate(dot(N, H));
            float VdotH = saturate(dot(V, H));
            float specPow = exp2(10.0 * (1.0 - roughness) + 1.0);
            float3 F = F0 + (1.0 - F0) * pow(1.0 - VdotH, 5.0);
            float3 spec = F * ((specPow + 2.0) * 0.125) * pow(NdotH, specPow);
            float3 diff = albedo * (1.0 - metallic) * (1.0 / 3.14159265);
            accumLight += (diff + spec) * light.colorAndFalloff.rgb * (NdotL * windowAtten * spotAtten);
        }
    }

    float4 prevHdr = uAccumSceneHdr[pixel];
    uAccumSceneHdr[pixel] = float4(prevHdr.rgb + accumLight, prevHdr.a);
}
