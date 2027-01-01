// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_shaders_post.cpp
 * @brief Embedded HLSL shader sources for auto-exposure, DLSS mask, WBOIT, VRS, TAA, volumetric/SSGI/SSR/contact shadows (M1 split)
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_cutover_internal.h"

const char* firedodoGetComputeAutoExposureHlsl() noexcept
{
    static const char* const kComputeAutoExposureHlsl = R"(
// Matches NativeD3D12WorldPostEngine::PostConstants (16 DWORDs at b0):
// [0..1]=gSourceSize, [2]=gTransfer, [3]=gFlags (bit1=useLastExposure, bit2=cinematicAdaptation),
// [4]=gLegacyGamma, [5]=gManualExposure, [6]=gTonemapMix, [7]=gCoefficient,
// [8]=gExposureMin, [9]=gExposureMax, [10]=gDiffuseScale, [11]=gSpeedError,
// [12]=gSpeedTarget, [13]=gDtSeconds, [14]=gTileCount (optional; auto-computed if 0),
// [15]=gGroupsX (optional; auto-computed if 0).
cbuffer AutoExposureCB : register(b0)
{
    uint2 gSourceSize;
    uint  gTransfer;
    uint  gFlags;
    float gLegacyGamma;
    float gManualExposure;
    float gTonemapMix;
    float gCoefficient;
    float gExposureMin;
    float gExposureMax;
    float gDiffuseScale;
    float gSpeedError;
    float gSpeedTarget;
    float gDtSeconds;
    uint  gTileCount;
    uint  gGroupsX;
};

Texture2D<float4>         gWorldHdr   : register(t0);
Texture2D<float>          gWorldDepth : register(t1);
RWStructuredBuffer<float> gTileLum    : register(u0);

groupshared float sTileLogLum[256];

[numthreads(16, 16, 1)]
void CSReduceLogLuminanceMain(
    uint3 groupId      : SV_GroupID,
    uint3 dispatchTid  : SV_DispatchThreadID,
    uint  groupIndex   : SV_GroupIndex)
{
    uint2 srcDim = gSourceSize;
    if (srcDim.x == 0u || srcDim.y == 0u)
    {
        gWorldHdr.GetDimensions(srcDim.x, srcDim.y);
    }

    // Stock Second Life luminanceF.glsl arithmetic luminance reduction: apply diffuseLuminanceScale
    // to world geometry (identified via depth buffer rather than worldHdr.a which now stores glowMask)
    // and leave sky unscaled so bright skies do not underexpose world scenes.
    float weightedLum = 0.0f;
    if (dispatchTid.x < srcDim.x && dispatchTid.y < srcDim.y)
    {
        const float4 rgba = gWorldHdr.Load(int3(dispatchTid.xy, 0));
        float3 c = (any(isnan(rgba.rgb)) || any(isinf(rgba.rgb)))
            ? float3(0.0f, 0.0f, 0.0f)
            : max(rgba.rgb, 0.0f);
        const float diffScale = (gDiffuseScale > 0.0f) ? gDiffuseScale : 1.0f;
        bool isWorldGeom = (rgba.a > 0.5f);
        if ((gFlags & 8u) != 0u)
        {
            uint2 depthDim = uint2(0u, 0u);
            gWorldDepth.GetDimensions(depthDim.x, depthDim.y);
            if (depthDim.x > 0u && depthDim.y > 0u)
            {
                const int2 depthPx = min(
                    int2((dispatchTid.xy * depthDim) / max(srcDim, uint2(1u, 1u))),
                    int2(depthDim) - int2(1, 1));
                const float rawD = gWorldDepth.Load(int3(depthPx, 0));
                const bool isReverseZ = ((gFlags & 16u) != 0u);
                isWorldGeom = isReverseZ ? (rawD > 1e-6f) : (rawD < (1.0f - 1e-6f));
            }
        }
        c *= isWorldGeom ? diffScale : 1.0f;
        const float lum = dot(c, float3(0.2126f, 0.7152f, 0.0722f));
        weightedLum = clamp(lum, 0.0f, 32.0f);
    }

#if defined(__SHADER_TARGET_MAJOR) && (__SHADER_TARGET_MAJOR >= 6)
    // R94 (ARCH D.2): SM 6.6 WaveActiveSum collapses 8 groupshared barrier passes to 1 barrier
    // while supporting any hardware wave width (16/32/64/128 lanes).
    const float waveSum = WaveActiveSum(weightedLum);
    const uint laneCount = max(WaveGetLaneCount(), 1u);
    const uint waveIdx = groupIndex / laneCount;
    const uint waveCount = min((256u + laneCount - 1u) / laneCount, 32u);
    if (WaveIsFirstLane() && waveIdx < 32u)
    {
        sTileLogLum[waveIdx] = waveSum;
    }
    GroupMemoryBarrierWithGroupSync();

    if (groupIndex == 0u)
    {
        float tileTotal = 0.0f;
        [loop]
        for (uint wi = 0u; wi < waveCount; ++wi)
        {
            tileTotal += sTileLogLum[wi];
        }
        const uint numGroupsX = (gGroupsX > 0u) ? gGroupsX : max((srcDim.x + 15u) >> 4u, 1u);
        const uint tileIdx = groupId.y * numGroupsX + groupId.x;
        gTileLum[tileIdx] = tileTotal * (1.0f / 256.0f);
    }
#else
    sTileLogLum[groupIndex] = weightedLum;
    GroupMemoryBarrierWithGroupSync();

    [unroll]
    for (uint stride = 128u; stride > 0u; stride >>= 1u)
    {
        if (groupIndex < stride)
        {
            sTileLogLum[groupIndex] += sTileLogLum[groupIndex + stride];
        }
        GroupMemoryBarrierWithGroupSync();
    }

    if (groupIndex == 0u)
    {
        const uint numGroupsX = (gGroupsX > 0u) ? gGroupsX : max((srcDim.x + 15u) >> 4u, 1u);
        const uint tileIdx = groupId.y * numGroupsX + groupId.x;
        gTileLum[tileIdx] = sTileLogLum[0] * (1.0f / 256.0f);
    }
#endif
}

StructuredBuffer<float> gTileLumIn : register(t0);
Texture2D<float>        gPrevExp   : register(t1);
RWTexture2D<float>      gOutExp    : register(u0);

groupshared float sAdaptLogLum[256];

[numthreads(256, 1, 1)]
void CSAdaptExposure1x1Main(uint groupIndex : SV_GroupIndex)
{
    uint2 srcDim = gSourceSize;
    uint effTileCount = gTileCount;
    if (effTileCount == 0u)
    {
        const uint gx = (gGroupsX > 0u) ? gGroupsX : max((srcDim.x + 15u) >> 4u, 1u);
        const uint gy = max((srcDim.y + 15u) >> 4u, 1u);
        effTileCount = max(gx * gy, 1u);
    }

    float threadSum = 0.0f;
    [loop]
    for (uint i = groupIndex; i < effTileCount; i += 256u)
    {
        threadSum += gTileLumIn[i];
    }

#if defined(__SHADER_TARGET_MAJOR) && (__SHADER_TARGET_MAJOR >= 6)
    const float waveSum = WaveActiveSum(threadSum);
    const uint laneCount = max(WaveGetLaneCount(), 1u);
    const uint waveIdx = groupIndex / laneCount;
    const uint waveCount = min((256u + laneCount - 1u) / laneCount, 32u);
    if (WaveIsFirstLane() && waveIdx < 32u)
    {
        sAdaptLogLum[waveIdx] = waveSum;
    }
    GroupMemoryBarrierWithGroupSync();

    if (groupIndex == 0u)
    {
        float adaptTotal = 0.0f;
        [loop]
        for (uint wi = 0u; wi < waveCount; ++wi)
        {
            adaptTotal += sAdaptLogLum[wi];
        }
        sAdaptLogLum[0] = adaptTotal;
    }
    if (groupIndex == 0u)
#else
    sAdaptLogLum[groupIndex] = threadSum;
    GroupMemoryBarrierWithGroupSync();

    [unroll]
    for (uint stride = 128u; stride > 0u; stride >>= 1u)
    {
        if (groupIndex < stride)
        {
            sAdaptLogLum[groupIndex] += sAdaptLogLum[groupIndex + stride];
        }
        GroupMemoryBarrierWithGroupSync();
    }

    if (groupIndex == 0u)
#endif
    {
        const float totalPixels = float(srcDim.x) * float(srcDim.y);
        const float normFactor = (totalPixels > 0.5f)
            ? (256.0f / totalPixels)
            : (1.0f / float(max(effTileCount, 1u)));
        const float averageLum = clamp(sAdaptLogLum[0] * normFactor, 0.0f, 32.0f);

        float expLo = gExposureMin;
        float expHi = gExposureMax;
        if (expLo == 0.0f && expHi == 0.0f)
        {
            expLo = 0.5f;
            expHi = 2.0f;
        }
        const float minExp = min(expLo, expHi);
        const float maxExp = max(expLo, expHi);

        const float safeCoeff = (gCoefficient > 1e-4f) ? gCoefficient : 0.5f;
        const float fraction = clamp(averageLum, 0.0f, safeCoeff) / safeCoeff;
        float s = lerp(expHi, expLo, fraction * fraction);
        s = clamp(s, minExp, maxExp);

        if ((gFlags & 2u) != 0u)
        {
            float prev = gPrevExp.Load(int3(0, 0, 0)).r;
            if (isnan(prev) || isinf(prev))
            {
                prev = s;
            }
            prev = clamp(prev, minExp, maxExp);

            const float safeErr = clamp((gSpeedError > 0.0f) ? gSpeedError : 0.05f, 1e-4f, 0.9999f);
            const float safeTarget = max((gSpeedTarget > 0.0f) ? gSpeedTarget : 1.0f, 1e-4f);
            const float speed = -log(safeErr) / safeTarget;
            const float safeDt = clamp((gDtSeconds > 0.0f) ? gDtSeconds : (1.0f / 60.0f), 0.0001f, 0.1f);

            if ((gFlags & 4u) != 0u)
            {
                const float darkToBright = saturate((prev - s) * 3.0f);
                const float adaptSpeed = lerp(speed * 0.70f, speed * 2.50f, darkToBright);
                s = lerp(prev, s, saturate(1.0f - exp(-adaptSpeed * safeDt)));
            }
            else
            {
                s = lerp(prev, s, saturate(1.0f - exp(-speed * safeDt)));
            }
            s = clamp(s, minExp, maxExp);
        }

        gOutExp[uint2(0u, 0u)] = max(s, 0.0f);
    }
}
)";
    return kComputeAutoExposureHlsl;
}

const char* firedodoGetDlssReactiveMaskComputeHlsl() noexcept
{
    static const char* const kDlssReactiveMaskComputeHlsl = R"(
cbuffer ReactiveCB : register(b0)
{
    uint2 gExtent;
    float gScale;
    uint gFlags; // bit 0: hasAlphaOptDepth, bit 1: writeTransparencyHint
};

Texture2D<float4>        gPreAlphaHdr          : register(t0);
Texture2D<float4>        gPostAlphaHdr         : register(t1);
Texture2D<uint>          gAlphaOptDepth        : register(t2);
RWTexture2D<unorm float> gReactiveMaskOut      : register(u0);
RWTexture2D<unorm float> gTransparencyHintOut  : register(u1);

groupshared float sBrightReact[10][10];
groupshared float sDarkReact[10][10];

// Paket 4: Separate brightening alpha overlays (particles/sparks/water glints -> full reactivity + 3x3 dilation)
// from darkening alpha coverage (dark hair strands over bright skin/sky -> gentle center-only cap <= 0.20, no 3x3 dilation)
// so DLSS / FSR / Native TAA smoothly anti-alias thin hair strands instead of rejecting temporal AA.
float2 evalParticleReactivityAt(int2 coord, int2 maxCoord, float scale)
{
    const int2 c = clamp(coord, int2(0, 0), maxCoord);
    float3 pre = gPreAlphaHdr.Load(int3(c, 0)).rgb;
    float3 post = gPostAlphaHdr.Load(int3(c, 0)).rgb;
    pre = (any(isnan(pre)) || any(isinf(pre))) ? float3(0.0f, 0.0f, 0.0f) : max(pre, 0.0f);
    post = (any(isnan(post)) || any(isinf(post))) ? float3(0.0f, 0.0f, 0.0f) : max(post, 0.0f);

    const float3 preRein = pre / (1.0f + pre);
    const float3 postRein = post / (1.0f + post);

    const float3 brightAdd = max(post - pre, float3(0.0f, 0.0f, 0.0f));
    const float3 brightRel = brightAdd / max(max(pre, post), float3(0.08f, 0.08f, 0.08f));
    const float3 brightPerc = max(postRein - preRein, float3(0.0f, 0.0f, 0.0f));
    const float maxBrightRaw = max(brightAdd.r, max(brightAdd.g, brightAdd.b));
    const float maxBrightRel = max(brightRel.r, max(brightRel.g, brightRel.b));
    const float maxBrightPerc = max(brightPerc.r, max(brightPerc.g, brightPerc.b));
    const float postPeak = max(post.r, max(post.g, post.b));
    // Distant-alpha SR/FSR fix: Reserve full reactivity + 3x3 dilation for genuine HDR sparks,
    // emissive particles, and water specular glints; keep normal LDR lit alpha foliage/lace/light
    // hair center-only (<= 0.30) so DLSS-SR / FSR 3 retain crisp subpixel temporal reconstruction.
    const float hdrSparkGate = max(
        smoothstep(0.85f, 1.35f, postPeak),
        smoothstep(0.55f, 0.95f, maxBrightRaw));
    const float rawBrightReact = saturate(max(maxBrightRel, max(maxBrightPerc * 7.5f, maxBrightRaw * 1.8f)) * scale);
    const float brightReact = rawBrightReact * hdrSparkGate;
    const float ldrLitAlphaReact = min(rawBrightReact * 0.32f, 0.30f);

    const float3 darkCover = max(pre - post, float3(0.0f, 0.0f, 0.0f));
    const float3 darkPerc = max(preRein - postRein, float3(0.0f, 0.0f, 0.0f));
    const float maxDarkPerc = max(darkPerc.r, max(darkPerc.g, darkPerc.b));
    const float maxDarkRaw = max(darkCover.r, max(darkCover.g, darkCover.b));
    const float darkReact = min(saturate(max(maxDarkPerc * 0.65f, maxDarkRaw * 0.18f) * scale), 0.20f);
    return float2(brightReact, max(darkReact, ldrLitAlphaReact));
}

[numthreads(8, 8, 1)]
void CSBuildDlssReactiveMask(
    uint3 groupId : SV_GroupID,
    uint3 gtid    : SV_GroupThreadID,
    uint3 dtid    : SV_DispatchThreadID)
{
    uint2 ext = gExtent;
    if (ext.x == 0u || ext.y == 0u)
    {
        gReactiveMaskOut.GetDimensions(ext.x, ext.y);
    }
    const int2 maxCoord = int2(max(int(ext.x) - 1, 0), max(int(ext.y) - 1, 0));
    const float scale = (isnan(gScale) || isinf(gScale)) ? 1.0f : max(gScale, 0.0f);
    const int2 tileOrigin = int2(groupId.xy * 8u) - int2(1, 1);
    const uint flatTid = gtid.y * 8u + gtid.x;

    // Cooperatively populate 10x10 apron so 3x3 max-dilation protects 1-2px bright sparks/particles across Halton(2,3) jitter shifts
    {
        const uint sx0 = flatTid % 10u;
        const uint sy0 = flatTid / 10u;
        const float2 r0 = (ext.x > 0u && ext.y > 0u)
            ? evalParticleReactivityAt(tileOrigin + int2(int(sx0), int(sy0)), maxCoord, scale)
            : float2(0.0f, 0.0f);
        sBrightReact[sy0][sx0] = r0.x;
        sDarkReact[sy0][sx0] = r0.y;
        const uint idx1 = flatTid + 64u;
        if (idx1 < 100u)
        {
            const uint sx1 = idx1 % 10u;
            const uint sy1 = idx1 / 10u;
            const float2 r1 = (ext.x > 0u && ext.y > 0u)
                ? evalParticleReactivityAt(tileOrigin + int2(int(sx1), int(sy1)), maxCoord, scale)
                : float2(0.0f, 0.0f);
            sBrightReact[sy1][sx1] = r1.x;
            sDarkReact[sy1][sx1] = r1.y;
        }
    }
    GroupMemoryBarrierWithGroupSync();

    if (dtid.x >= ext.x || dtid.y >= ext.y)
    {
        return;
    }

    float brightNeighborMax = 0.0f;
    float brightNeighborSum = 0.0f;
    [unroll]
    for (uint dy = 0u; dy < 3u; ++dy)
    {
        [unroll]
        for (uint dx = 0u; dx < 3u; ++dx)
        {
            const float nb = sBrightReact[gtid.y + dy][gtid.x + dx];
            brightNeighborMax = max(brightNeighborMax, nb);
            if (dx != 1u || dy != 1u)
            {
                brightNeighborSum += nb;
            }
        }
    }
    const float centerBright = sBrightReact[gtid.y + 1u][gtid.x + 1u];
    const float centerDark = sDarkReact[gtid.y + 1u][gtid.x + 1u];
    // Distant 1-2px emissive lights / fairy-light beads must keep DLSS-SR / FSR 3 / TAA temporal
    // anti-aliasing instead of receiving reactive=1.0 + 3x3 dilation (which exposes raw Halton jitter
    // strobing). Gate full reactivity + 3x3 dilation by 8-neighbor bright support so isolated tiny
    // lights stay calm (<= 0.18, center-only) while broad moving sparks/glints remain ghost-free.
    const float neighborSupport = brightNeighborSum * (1.0f / 8.0f);
    const float broadOverlayGate = smoothstep(0.18f, 0.48f, neighborSupport);
    const float compactCenterReact = min(centerBright * 0.22f, 0.18f);
    const float broadCenterReact = min(centerBright, 0.72f);
    const float effectiveBrightCenter = lerp(compactCenterReact, broadCenterReact, broadOverlayGate);
    const float effectiveBrightDilated = min(brightNeighborMax * 0.72f, 0.65f) * broadOverlayGate;
    gReactiveMaskOut[dtid.xy] = saturate(max(max(effectiveBrightCenter, effectiveBrightDilated), centerDark));
    // Fas 3 S4: Export exact physical water/glass/alpha coverage (1 - T) from unified optical depth to DLSS-RR TransparencyHint.
    if ((gFlags & 2u) != 0u)
    {
        float transHint = 0.0f;
        if ((gFlags & 1u) != 0u)
        {
            const uint tauQ = gAlphaOptDepth.Load(int3(dtid.xy, 0));
            if (tauQ > 0u)
            {
                transHint = saturate(1.0f - exp(-float(tauQ) * (1.0f / 4096.0f)));
            }
        }
        gTransparencyHintOut[dtid.xy] = transHint;
    }
}
)";
    return kDlssReactiveMaskComputeHlsl;
}

const char* firedodoGetWboitResolveHlsl() noexcept
{
    static const char* const kWboitResolveHlsl = R"(
Texture2D<float4> tWboitAccum  : register(t0);
Texture2D<float>  tWboitReveal : register(t1);
RWTexture2D<uint> uAlphaOptDepth : register(u0);
cbuffer WboitResolveCB : register(b0)
{
    uint uEnableOptDepth;
};

float4 VSWboitResolveFullScreen(uint vid : SV_VertexID) : SV_Position
{
    float2 uv = float2((vid << 1u) & 2u, vid & 2u);
    return float4(uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f), 0.0f, 1.0f);
}

float4 PSWboitResolve(float4 pos : SV_Position) : SV_Target0
{
    const int2 center = int2(pos.xy);
    const float reveal = saturate(tWboitReveal.Load(int3(center, 0)));
    if (reveal >= 0.9999f)
    {
        discard;
    }
    const float4 accum = tWboitAccum.Load(int3(center, 0));
    if (!all(isfinite(accum)) || accum.a <= 1e-5f)
    {
        discard;
    }
    if (uEnableOptDepth != 0u && reveal < 0.9995f)
    {
        const uint tauQ = min(uint(-log(max(reveal, 1e-4f)) * 4096.0f + 0.5f), 40960u);
        if (tauQ > 0u)
        {
            InterlockedAdd(uAlphaOptDepth[uint2(center)], tauQ);
        }
    }
    const float3 avgColor = max(accum.rgb / max(accum.a, 1e-5f), float3(0.0f, 0.0f, 0.0f));
    const float outAlpha = saturate(1.0f - reveal);
    return float4(avgColor, outAlpha);
}
)";
    return kWboitResolveHlsl;
}

const char* firedodoGetPpllOitResolveAndClearHlsl() noexcept
{
    static const char* const kPpllOitResolveAndClearHlsl = R"(
Texture2D<float4>         tWboitAccum    : register(t0);
Texture2D<float>          tWboitReveal   : register(t1);
RWTexture2D<uint>         uAlphaOptDepth : register(u0);
RWTexture2D<uint>         gPpllHead      : register(u1);
RWStructuredBuffer<uint4> gPpllNodes     : register(u2);

cbuffer PpllOitCB : register(b0)
{
    // Clear CS:   x=mode (0=full head clear + counter init, 1=counter-only reset), y=width, z=height, w=maxNodes
    // Resolve PS: x=enableOptDepth, y=reverseZ, z=maxNodes, w=reserved
    uint4 uPpllParams;
};

[numthreads(8, 8, 1)]
void CSPpllClearMain(uint3 dtid : SV_DispatchThreadID)
{
    const uint mode     = uPpllParams.x;
    const uint width    = uPpllParams.y;
    const uint height   = uPpllParams.z;
    const uint maxNodes = uPpllParams.w;

    if (dtid.x == 0u && dtid.y == 0u)
    {
        gPpllNodes[0] = uint4(0u, maxNodes, 0u, 0u);
    }
    if (mode != 0u)
    {
        return;
    }
    if (dtid.x < width && dtid.y < height)
    {
        gPpllHead[dtid.xy] = 0u;
    }
}

float4 VSPpllResolveFullScreen(uint vid : SV_VertexID) : SV_Position
{
    float2 uv = float2((vid << 1u) & 2u, vid & 2u);
    return float4(uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f), 0.0f, 1.0f);
}

float4 PSPpllResolve(float4 pos : SV_Position) : SV_Target0
{
    const int2 center = int2(pos.xy);
    const uint2 px = uint2(center);
    const uint head = gPpllHead[px];
    if (head != 0u)
    {
        // Clear head pointer in-place within the exact gather scissor so subsequent brackets/frames
        // start at 0u with zero full-screen clear cost.
        gPpllHead[px] = 0u;
    }

    const uint enableOptDepth = uPpllParams.x;
    const uint reverseZ       = uPpllParams.y;
    const uint maxNodes       = uPpllParams.z;
    const bool ppllOverflow   = (gPpllNodes[0].x > maxNodes);

    if (head == 0u && !ppllOverflow)
    {
        discard;
    }

    const float wboitReveal = ppllOverflow ? saturate(tWboitReveal.Load(int3(center, 0))) : 1.0f;
    if (head == 0u && wboitReveal >= 0.9999f)
    {
        discard;
    }

    // Fast single-layer path: skips the 64-register insertion-sort arrays on pixels with 1 fragment
    // and zero overflow (common on avatar clothing edges and sparse hair strands).
    if (head != 0u && head <= maxNodes && !ppllOverflow)
    {
        const uint4 firstNode = gPpllNodes[head];
        if (firstNode.w == 0u)
        {
            const float3 rgb0 = float3(
                f16tof32(firstNode.x & 0xFFFFu),
                f16tof32(firstNode.x >> 16u),
                f16tof32(firstNode.y & 0xFFFFu));
            const float a0 = saturate(f16tof32(firstNode.y >> 16u));
            const float trans0 = saturate(1.0f - a0);
            if (trans0 >= 0.9999f)
            {
                discard;
            }
            if (enableOptDepth != 0u && trans0 < 0.9995f)
            {
                const uint tauQ0 = min(uint(-log(max(trans0, 1e-4f)) * 4096.0f + 0.5f), 40960u);
                if (tauQ0 > 0u)
                {
                    InterlockedAdd(uAlphaOptDepth[px], tauQ0);
                }
            }
            const float3 premul0 = rgb0 * a0;
            const float3 safe0 = all(isfinite(premul0)) ? max(premul0, float3(0.0f, 0.0f, 0.0f)) : float3(0.0f, 0.0f, 0.0f);
            return float4(safe0, a0);
        }
    }

    static const uint kMaxSorted = 16u;
    static const uint kMaxWalk   = 48u;
    uint  sRg[kMaxSorted];
    uint  sBa[kMaxSorted];
    float sZ[kMaxSorted];
    uint  sOrder[kMaxSorted]; // Monotonic nodeIdx tie-breaker so coplanar makeup/clothing layers never flicker (#19)
    uint  sCount = 0u;

    float3 tailAccumRgb = float3(0.0f, 0.0f, 0.0f);
    float  tailAccumW   = 0.0f;
    float  tailReveal   = 1.0f;

    uint curr = head;
    uint walked = 0u;
    [loop]
    while (curr != 0u && curr <= maxNodes && walked < kMaxWalk)
    {
        const uint4 node = gPpllNodes[curr];
        const uint nodeOrder = curr;
        const float z = asfloat(node.z);
        const uint next = node.w;
        ++walked;

        bool insertHere = (sCount < kMaxSorted);
        if (!insertHere)
        {
            const float farthestZ = sZ[kMaxSorted - 1u];
            insertHere = (z != farthestZ)
                ? ((reverseZ != 0u) ? (z > farthestZ) : (z < farthestZ))
                : (nodeOrder > sOrder[kMaxSorted - 1u]);
        }

        if (insertHere)
        {
            if (sCount == kMaxSorted)
            {
                const uint evRg = sRg[kMaxSorted - 1u];
                const uint evBa = sBa[kMaxSorted - 1u];
                const float3 evRgb = float3(
                    f16tof32(evRg & 0xFFFFu),
                    f16tof32(evRg >> 16u),
                    f16tof32(evBa & 0xFFFFu));
                const float evA = saturate(f16tof32(evBa >> 16u));
                tailAccumRgb += evRgb * evA;
                tailAccumW   += evA;
                tailReveal   *= (1.0f - evA);
            }
            else
            {
                ++sCount;
            }

            uint ins = sCount - 1u;
            [loop]
            while (ins > 0u)
            {
                const float prevZ = sZ[ins - 1u];
                const bool closerThanPrev = (z != prevZ)
                    ? ((reverseZ != 0u) ? (z > prevZ) : (z < prevZ))
                    : (nodeOrder > sOrder[ins - 1u]);
                if (!closerThanPrev)
                {
                    break;
                }
                sRg[ins]    = sRg[ins - 1u];
                sBa[ins]    = sBa[ins - 1u];
                sZ[ins]     = prevZ;
                sOrder[ins] = sOrder[ins - 1u];
                --ins;
            }
            sRg[ins]    = node.x;
            sBa[ins]    = node.y;
            sZ[ins]     = z;
            sOrder[ins] = nodeOrder;
        }
        else
        {
            const float3 evRgb = float3(
                f16tof32(node.x & 0xFFFFu),
                f16tof32(node.x >> 16u),
                f16tof32(node.y & 0xFFFFu));
            const float evA = saturate(f16tof32(node.y >> 16u));
            tailAccumRgb += evRgb * evA;
            tailAccumW   += evA;
            tailReveal   *= (1.0f - evA);
        }
        curr = next;
    }

    // Exact front-to-back Porter-Duff OVER compositing of the top 16 closest layers.
    float3 accumRgb = float3(0.0f, 0.0f, 0.0f);
    float  trans    = 1.0f;
    [loop]
    for (uint i = 0u; i < sCount; ++i)
    {
        const float3 rgb = float3(
            f16tof32(sRg[i] & 0xFFFFu),
            f16tof32(sRg[i] >> 16u),
            f16tof32(sBa[i] & 0xFFFFu));
        const float a = saturate(f16tof32(sBa[i] >> 16u));
        accumRgb += trans * (rgb * a);
        trans    *= (1.0f - a);
        if (trans < 1e-3f)
        {
            trans = 0.0f;
            break;
        }
    }

    // Merge evicted layers #17..#48 behind the 16 exact layers.
    if (trans > 1e-4f && tailAccumW > 1e-5f && tailReveal < 0.9999f)
    {
        const float3 tailAvg = max(tailAccumRgb / max(tailAccumW, 1e-5f), float3(0.0f, 0.0f, 0.0f));
        const float tailA = saturate(1.0f - tailReveal);
        accumRgb += trans * (tailAvg * tailA);
        trans    *= tailReveal;
    }

    // Merge any WBOIT pool-overflow tail behind the exact PPLL layers so zero fragments drop.
    if (trans > 1e-4f && wboitReveal < 0.9999f)
    {
        const float4 wboitAccum = tWboitAccum.Load(int3(center, 0));
        if (all(isfinite(wboitAccum)) && wboitAccum.a > 1e-5f)
        {
            const float3 wboitAvg = max(wboitAccum.rgb / max(wboitAccum.a, 1e-5f), float3(0.0f, 0.0f, 0.0f));
            const float wboitA = saturate(1.0f - wboitReveal);
            accumRgb += trans * (wboitAvg * wboitA);
            trans    *= wboitReveal;
        }
    }

    if (trans >= 0.9999f)
    {
        discard;
    }

    if (enableOptDepth != 0u && trans < 0.9995f)
    {
        const uint tauQ = min(uint(-log(max(trans, 1e-4f)) * 4096.0f + 0.5f), 40960u);
        if (tauQ > 0u)
        {
            InterlockedAdd(uAlphaOptDepth[px], tauQ);
        }
    }

    const float outCov = saturate(1.0f - trans);
    const float3 safeOut = all(isfinite(accumRgb)) ? max(accumRgb, float3(0.0f, 0.0f, 0.0f)) : float3(0.0f, 0.0f, 0.0f);
    // Premultiplied RGB + coverage alpha; blended onto worldHdr with SrcBlend=ONE, DestBlend=INV_SRC_ALPHA.
    return float4(safeOut, outCov);
}
)";
    return kPpllOitResolveAndClearHlsl;
}

const char* firedodoGetNativeVrsComputeHlsl() noexcept
{
    static const char* const kNativeVrsComputeHlsl = R"(
cbuffer VrsCB : register(b0)
{
    uint2 gRenderExtent;
    uint  gTileSize;
    uint  gHasValidPrevLuma;
};

Texture2D<float4>        gHdrSrc         : register(t0);
Texture2D<float>         gPrevLumaIn     : register(t1);
RWTexture2D<unorm float> gPrevLumaOut    : register(u0);
RWTexture2D<uint>        gShadingRateOut : register(u1);

[numthreads(8, 8, 1)]
void CSVrsDownsampleHdrLumaMain(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= gRenderExtent.x || dtid.y >= gRenderExtent.y)
    {
        return;
    }
    float3 hdr = gHdrSrc.Load(int3(int2(dtid.xy), 0)).rgb;
    hdr = (any(isnan(hdr)) || any(isinf(hdr))) ? float3(0.0f, 0.0f, 0.0f) : max(hdr, 0.0f);
    // R79 (C5): Apply live adapted exposure (bound in t1 when available, fallback manual exposure in
    // gHasValidPrevLuma float bits) + perceptual gamma compression so dark club skin/details do not
    // collapse below VRS gradient thresholds.
    const float fallbackExp = max(asfloat(gHasValidPrevLuma), 0.25f);
    const float texExp = gPrevLumaIn.Load(int3(0, 0, 0));
    const float expScale = (texExp > 1e-4f && isfinite(texExp)) ? clamp(texExp, 0.05f, 32.0f) : clamp(fallbackExp, 0.05f, 32.0f);
    const float exposedLuma = dot(hdr, float3(0.2126f, 0.7152f, 0.0722f)) * expScale;
    const float compressed = saturate(exposedLuma / (1.0f + exposedLuma));
    gPrevLumaOut[dtid.xy] = pow(compressed, 1.0f / 2.2f);
}

[numthreads(8, 8, 1)]
void CSVrsBuildShadingRateImageMain(uint3 dtid : SV_DispatchThreadID)
{
    uint sriW = 0u;
    uint sriH = 0u;
    gShadingRateOut.GetDimensions(sriW, sriH);
    if (dtid.x >= sriW || dtid.y >= sriH)
    {
        return;
    }
    if (gHasValidPrevLuma == 0u || gTileSize == 0u || gRenderExtent.x == 0u || gRenderExtent.y == 0u)
    {
        gShadingRateOut[dtid.xy] = 0u;
        return;
    }
    const int2 maxCoord = int2(max(int(gRenderExtent.x) - 1, 0), max(int(gRenderExtent.y) - 1, 0));
    const int2 tileOrg = int2(dtid.xy * gTileSize);
    float maxGrad = 0.0f;
    for (uint oy = 0u; oy < gTileSize; ++oy)
    {
        for (uint ox = 0u; ox < gTileSize; ++ox)
        {
            const int2 p = min(tileOrg + int2(int(ox), int(oy)), maxCoord);
            const int2 pxRight = min(p + int2(1, 0), maxCoord);
            const int2 pxDown = min(p + int2(0, 1), maxCoord);
            const float l0 = gPrevLumaIn.Load(int3(p, 0));
            const float lx = gPrevLumaIn.Load(int3(pxRight, 0));
            const float ly = gPrevLumaIn.Load(int3(pxDown, 0));
            maxGrad = max(maxGrad, max(abs(l0 - lx), abs(l0 - ly)));
        }
    }
    uint rate = 5u; // D3D12_SHADING_RATE_2X2
    if (maxGrad >= 0.14f)
    {
        rate = 0u; // D3D12_SHADING_RATE_1X1
    }
    else if (maxGrad >= 0.06f)
    {
        rate = 4u; // D3D12_SHADING_RATE_2X1
    }
    gShadingRateOut[dtid.xy] = rate;
}
)";
    return kNativeVrsComputeHlsl;
}

const char* firedodoGetNativeTaaResolveComputeHlsl() noexcept
{
    static const char* const kNativeTaaResolveComputeHlsl = R"(
cbuffer NativeTaaCB : register(b0)
{
    uint2  gOutExtent;
    uint2  gRenderExtent;
    float2 gMotionScale;
    uint   gResetHistory;
    float  gBlendAlpha;
    float2 gJitterUv;
    uint   gReverseZ;
    uint   gHasReactiveMask;
};

Texture2D<float4>   gCurrHdr      : register(t0);
Texture2D<float4>   gHistoryHdr   : register(t1);
Texture2D<float2>   gVelocity     : register(t2);
Texture2D<float>    gSceneDepth   : register(t3);
Texture2D<float>    gReactiveMask : register(t4);
SamplerState        gLinearClamp  : register(s0);
RWTexture2D<float4> gResolvedOut  : register(u0);
RWTexture2D<float4> gHistoryOut   : register(u1);

float3 sanitizeTaaHdr(float3 c)
{
    return (any(isnan(c)) || any(isinf(c))) ? float3(0.0f, 0.0f, 0.0f) : max(c, 0.0f);
}

float3 rgbToTonemappedYCoCg(float3 hdr)
{
    const float m = max(hdr.r, max(hdr.g, hdr.b));
    const float3 tm = hdr / (1.0f + m);
    const float y  = 0.25f * tm.r + 0.5f * tm.g + 0.25f * tm.b;
    const float co = 0.5f * tm.r - 0.5f * tm.b;
    const float cg = -0.25f * tm.r + 0.5f * tm.g - 0.25f * tm.b;
    return float3(y, co, cg);
}

float3 yCoCgToHdr(float3 ycc)
{
    const float t = ycc.x - ycc.z;
    const float g = ycc.x + ycc.z;
    const float r = t + ycc.y;
    const float b = t - ycc.y;
    const float3 tm = clamp(float3(r, g, b), 0.0f, 0.985f);
    const float m = max(tm.r, max(tm.g, tm.b));
    return max(tm / max(1.0f - m, 0.02f), 0.0f);
}

float taaLanczos2(float x)
{
    const float ax = abs(x);
    if (ax < 1e-4f) return 1.0f;
    if (ax >= 2.0f) return 0.0f;
    const float pix = 3.14159265f * ax;
    return (sin(pix) / pix) * (sin(pix * 0.5f) / (pix * 0.5f));
}

float4 sampleTaaHistoryCatmullRom(float2 uv, float2 texSize)
{
    const float2 samplePos = uv * texSize;
    const float2 texPos1 = floor(samplePos - 0.5f) + 0.5f;
    const float2 f = samplePos - texPos1;
    const float2 w0 = f * (-0.5f + f * (1.0f - 0.5f * f));
    const float2 w1 = 1.0f + f * f * (-2.5f + 1.5f * f);
    const float2 w2 = f * (0.5f + f * (2.0f - 1.5f * f));
    const float2 w3 = f * f * (-0.5f + 0.5f * f);
    const float2 w12 = w1 + w2;
    const float2 offset12 = w2 / max(w12, float2(1e-5f, 1e-5f));
    const float2 texPos0 = texPos1 - 1.0f;
    const float2 texPos3 = texPos1 + 2.0f;
    const float2 texPos12 = texPos1 + offset12;
    const float2 invSize = 1.0f / max(texSize, float2(1.0f, 1.0f));
    const float2 uv0  = saturate(texPos0 * invSize);
    const float2 uv3  = saturate(texPos3 * invSize);
    const float2 uv12 = saturate(texPos12 * invSize);

    const float4 s0 = gHistoryHdr.SampleLevel(gLinearClamp, float2(uv12.x, uv0.y), 0.0f);
    const float4 s1 = gHistoryHdr.SampleLevel(gLinearClamp, float2(uv0.x, uv12.y), 0.0f);
    const float4 s2 = gHistoryHdr.SampleLevel(gLinearClamp, float2(uv12.x, uv12.y), 0.0f);
    const float4 s3 = gHistoryHdr.SampleLevel(gLinearClamp, float2(uv3.x, uv12.y), 0.0f);
    const float4 s4 = gHistoryHdr.SampleLevel(gLinearClamp, float2(uv12.x, uv3.y), 0.0f);
    float3 result = 0.0f;
    result += sanitizeTaaHdr(s0.rgb) * (w12.x * w0.y);
    result += sanitizeTaaHdr(s1.rgb) * (w0.x * w12.y);
    result += sanitizeTaaHdr(s2.rgb) * (w12.x * w12.y);
    result += sanitizeTaaHdr(s3.rgb) * (w3.x * w12.y);
    result += sanitizeTaaHdr(s4.rgb) * (w12.x * w3.y);
    const float weightSum = w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y;
    const float histAccum = saturate(s2.a);
    return float4(sanitizeTaaHdr(result / max(weightSum, 1e-4f)), histAccum);
}

[numthreads(8, 8, 1)]
void CSNativeTaaResolveMain(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= gOutExtent.x || dtid.y >= gOutExtent.y)
    {
        return;
    }
    const int2 outPx = int2(dtid.xy);
    const bool isNative1to1 = (gOutExtent.x == gRenderExtent.x && gOutExtent.y == gRenderExtent.y);
    const float2 outUv = (float2(outPx) + float2(0.5f, 0.5f)) / float2(max(gOutExtent.x, 1u), max(gOutExtent.y, 1u));
    const int2 maxRenderCoord = int2(max(int(gRenderExtent.x) - 1, 0), max(int(gRenderExtent.y) - 1, 0));
    const int2 renderPx = isNative1to1
        ? clamp(outPx, int2(0, 0), maxRenderCoord)
        : clamp(int2(outUv * float2(gRenderExtent)), int2(0, 0), maxRenderCoord);

    const float2 renderSzF = float2(max(gRenderExtent.x, 1u), max(gRenderExtent.y, 1u));
    const float2 halfRenderTexel = 0.5f / renderSzF;
    const float2 unjitteredCurrUv = clamp(outUv + gJitterUv, halfRenderTexel, 1.0f - halfRenderTexel);
    const float4 currSample = isNative1to1
        ? gCurrHdr.Load(int3(renderPx, 0))
        : gCurrHdr.SampleLevel(gLinearClamp, unjitteredCurrUv, 0.0f);
    float3 currHdr = sanitizeTaaHdr(currSample.rgb);
    float taauSampleBoost = 1.0f;
    if (!isNative1to1)
    {
        // R81 (B17): Jitter-aware Lanczos-2 neighborhood reconstruction + sub-pixel hit proximity weight for TAAU.
        const float2 srcPos = unjitteredCurrUv * renderSzF - 0.5f;
        const int2 srcCenter = clamp(int2(round(srcPos)), int2(0, 0), maxRenderCoord);
        const float2 subOff = srcPos - float2(srcCenter);
        float3 lSum = 0.0f;
        float wSum = 0.0f;
        [unroll]
        for (int ly = -1; ly <= 1; ++ly)
        {
            [unroll]
            for (int lx = -1; lx <= 1; ++lx)
            {
                const int2 lp = clamp(srcCenter + int2(lx, ly), int2(0, 0), maxRenderCoord);
                const float2 d = float2(lp) - srcPos;
                const float w = max(0.0f, taaLanczos2(d.x) * taaLanczos2(d.y));
                lSum += sanitizeTaaHdr(gCurrHdr.Load(int3(lp, 0)).rgb) * w;
                wSum += w;
            }
        }
        if (wSum > 1e-4f)
        {
            currHdr = sanitizeTaaHdr(lSum / wSum);
        }
        const float subpxDist = length(subOff);
        taauSampleBoost = lerp(1.45f, 0.72f, saturate(subpxDist * 1.414f));
    }

    // R81 (B16): Nearest-depth 3x3 velocity dilation (picks foreground silhouette velocity instead of longest vector).
    int2 bestVelPx = renderPx;
    float bestDepth = gSceneDepth.Load(int3(renderPx, 0));
    [unroll]
    for (int dy = -1; dy <= 1; ++dy)
    {
        [unroll]
        for (int dx = -1; dx <= 1; ++dx)
        {
            const int2 vc = clamp(renderPx + int2(dx, dy), int2(0, 0), maxRenderCoord);
            const float d = gSceneDepth.Load(int3(vc, 0));
            const bool closer = (gReverseZ != 0u) ? (d > bestDepth) : (d < bestDepth);
            if (closer)
            {
                bestDepth = d;
                bestVelPx = vc;
            }
        }
    }
    float2 vel = gVelocity.Load(int3(bestVelPx, 0)).xy;
    if (any(isnan(vel)) || any(isinf(vel)))
    {
        vel = float2(0.0f, 0.0f);
    }

    // R81 (B16): Reuse alpha/water/particle reactive mask to eliminate ghosting on hair/particles/water.
    const float reactive = (gHasReactiveMask != 0u)
        ? saturate(gReactiveMask.SampleLevel(gLinearClamp, outUv, 0.0f))
        : 0.0f;

    const float motionPx = length(vel);
    const float2 prevUv = outUv + vel * gMotionScale;
    float3 outHdr = currHdr;
    float outAccumNorm = 1.0f / 16.0f;
    if (gResetHistory == 0u &&
        !any(isnan(prevUv)) && !any(isinf(prevUv)) &&
        prevUv.x >= 0.0f && prevUv.x <= 1.0f &&
        prevUv.y >= 0.0f && prevUv.y <= 1.0f)
    {
        float3 nbMin = float3(1e6f, 1e6f, 1e6f);
        float3 nbMax = float3(-1e6f, -1e6f, -1e6f);
        float3 m1 = float3(0.0f, 0.0f, 0.0f);
        float3 m2 = float3(0.0f, 0.0f, 0.0f);
        [unroll]
        for (int dy = -1; dy <= 1; ++dy)
        {
            [unroll]
            for (int dx = -1; dx <= 1; ++dx)
            {
                const int2 c = clamp(renderPx + int2(dx, dy), int2(0, 0), maxRenderCoord);
                const float3 yc = rgbToTonemappedYCoCg(sanitizeTaaHdr(gCurrHdr.Load(int3(c, 0)).rgb));
                nbMin = min(nbMin, yc);
                nbMax = max(nbMax, yc);
                m1 += yc;
                m2 += yc * yc;
            }
        }
        const float3 currYc = rgbToTonemappedYCoCg(currHdr);
        const float3 meanYc = m1 * (1.0f / 9.0f);
        const float3 varYc = max(m2 * (1.0f / 9.0f) - meanYc * meanYc, 0.0f);
        const float3 stdYc = sqrt(varYc);
        const float motionFactor = saturate(motionPx * 0.06f);
        const float gamma = lerp(lerp(1.20f, 0.90f, motionFactor), 0.72f, reactive);
        const float3 clipMin = max(nbMin, meanYc - gamma * stdYc);
        const float3 clipMax = min(nbMax, meanYc + gamma * stdYc);

        const float4 histSample = sampleTaaHistoryCatmullRom(prevUv, float2(max(gOutExtent.x, 1u), max(gOutExtent.y, 1u)));
        const float3 histYc = clamp(rgbToTonemappedYCoCg(histSample.rgb), clipMin, clipMax);
        // R81 (B17): Track per-pixel temporal sample accumulation count in history alpha.
        const float prevAccumCount = clamp(histSample.a * 16.0f, 0.0f, 16.0f);
        const float nextAccumCount = clamp(prevAccumCount * (1.0f - reactive * 0.85f) * (1.0f - motionFactor * 0.35f) + 1.0f, 1.0f, 16.0f);
        outAccumNorm = nextAccumCount * (1.0f / 16.0f);
        const float convAlpha = max(clamp(gBlendAlpha * taauSampleBoost, 0.06f, 0.65f), rcp(nextAccumCount));
        const float dynAlpha = lerp(lerp(convAlpha, 0.38f, saturate(motionPx * 0.04f)), 0.84f, reactive);
        const float3 resolvedYc = lerp(histYc, currYc, saturate(dynAlpha));
        outHdr = yCoCgToHdr(resolvedYc);
    }
    gResolvedOut[outPx] = float4(outHdr, currSample.a);
    gHistoryOut[outPx] = float4(outHdr, outAccumNorm);
}
)";
    return kNativeTaaResolveComputeHlsl;
}

const char* firedodoGetNativeVolumetricRaysComputeHlsl() noexcept
{
    static const char* const kNativeVolumetricRaysComputeHlsl = R"(
cbuffer VolRaysCB : register(b0)
{
    uint   uFullWidth;
    uint   uFullHeight;
    uint   uHalfWidth;
    uint   uHalfHeight;
    float  uSunScreenX;
    float  uSunScreenY;
    float  uDensity;
    float  uSunVisWeight;
    float3 uSunColor;
    uint   uReverseZ;
};

Texture2D<float>    gSceneDepth     : register(t0);
Texture2D<float4>   gVolRaysHalfSrv : register(t1);
SamplerState        gLinearClamp    : register(s0);
RWTexture2D<float4> gVolRaysHalfUav : register(u0);
RWTexture2D<float4> gWorldHdrUav    : register(u1);

bool isVolRaysSkyDepth(float rawD)
{
    // R78 (B10): Match exact cleared far-plane depth (1e-6 / 0.999999) so distant geometry beyond ~200m
    // in non-reverse-Z depth buffers is not misclassified as sky.
    return (uReverseZ != 0u) ? (rawD <= 1e-6f) : (rawD >= 0.999999f);
}

[numthreads(8, 8, 1)]
void CSVolumetricRaysHalfRes(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= uHalfWidth || dtid.y >= uHalfHeight)
    {
        return;
    }
    // R84 (B10): Zero shafts when neither sun nor moon is above horizon (uSunVisWeight <= 0.001).
    if (uSunVisWeight <= 0.001f)
    {
        gVolRaysHalfUav[dtid.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }
    const float2 uv = (float2(dtid.xy) + 0.5f) / float2(max(uHalfWidth, 1u), max(uHalfHeight, 1u));
    const float2 sunUv = float2(uSunScreenX, uSunScreenY);
    float2 delta = sunUv - uv;
    const float rayLen = length(delta);
    const float maxRay = 0.85f;
    if (rayLen > maxRay && rayLen > 1e-5f)
    {
        delta *= (maxRay / rayLen);
    }

    const int2 maxFull = int2(max(int(uFullWidth) - 1, 0), max(int(uFullHeight) - 1, 0));
    const int2 centerFullPx = clamp(int2(uv * float2(uFullWidth, uFullHeight)), int2(0, 0), maxFull);
    const bool centerIsSky = isVolRaysSkyDepth(gSceneDepth.Load(int3(centerFullPx, 0)));

    const float jitter = frac(52.9829189f * frac(dot(float2(dtid.xy), float2(0.06711056f, 0.00583715f))));
    static const uint kSamples = 24u;
    const float invSamples = 1.0f / float(kSamples);

    float accumShaft = 0.0f;
    float illumDecay = 1.0f;
    [loop]
    for (uint i = 0u; i < kSamples; ++i)
    {
        const float t = (float(i) + jitter) * invSamples;
        const float2 sUv = uv + delta * t;
        const float2 edge = saturate(min(sUv, 1.0f - sUv) * 14.0f);
        const float edgeFade = edge.x * edge.y;
        if (edgeFade > 0.001f)
        {
            const int2 sPx = clamp(int2(sUv * float2(uFullWidth, uFullHeight)), int2(0, 0), maxFull);
            const float sDepth = gSceneDepth.Load(int3(sPx, 0));
            const float skyLit = isVolRaysSkyDepth(sDepth) ? 1.0f : 0.0f;
            accumShaft += skyLit * illumDecay * edgeFade;
        }
        illumDecay *= 0.915f;
    }

    // R84 (B10): Henyey-Greenstein Mie forward-scatter phase matching volumetric fog shafts.
    const float cosAng = saturate(1.0f - rayLen * 0.85f);
    const float gMie = 0.72f;
    const float hgDenom = max(1.0f + gMie * gMie - 2.0f * gMie * cosAng, 0.08f);
    const float miePhase = clamp((1.0f - gMie * gMie) / (4.0f * 3.14159265f * pow(hgDenom, 1.5f)), 0.0f, 2.2f);
    const float radialAtten = exp(-rayLen * 0.95f) * (0.45f + 0.55f * miePhase);
    const float energy = (accumShaft * invSamples) * radialAtten * saturate(uSunVisWeight) * clamp(uDensity, 0.0f, 3.0f) * 0.42f;
    const float3 shaftRgb = clamp(uSunColor, 0.0f, 4.0f) * energy;
    gVolRaysHalfUav[dtid.xy] = float4(shaftRgb, centerIsSky ? 1.0f : 0.0f);
}

[numthreads(8, 8, 1)]
void CSVolumetricRaysComposite(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= uFullWidth || dtid.y >= uFullHeight)
    {
        return;
    }
    const int2 fullPx = int2(dtid.xy);
    const bool centerIsSky = isVolRaysSkyDepth(gSceneDepth.Load(int3(fullPx, 0)));
    const float2 uv = (float2(fullPx) + 0.5f) / float2(max(uFullWidth, 1u), max(uFullHeight, 1u));
    const float4 bilinearShaft = gVolRaysHalfSrv.SampleLevel(gLinearClamp, uv, 0.0f);

    const float2 halfPos = uv * float2(uHalfWidth, uHalfHeight) - 0.5f;
    const int2 h00 = clamp(int2(floor(halfPos)), int2(0, 0), int2(max(int(uHalfWidth) - 1, 0), max(int(uHalfHeight) - 1, 0)));
    const int2 h11 = clamp(h00 + int2(1, 1), int2(0, 0), int2(max(int(uHalfWidth) - 1, 0), max(int(uHalfHeight) - 1, 0)));
    const float4 s00 = gVolRaysHalfSrv.Load(int3(h00.x, h00.y, 0));
    const float4 s10 = gVolRaysHalfSrv.Load(int3(h11.x, h00.y, 0));
    const float4 s01 = gVolRaysHalfSrv.Load(int3(h00.x, h11.y, 0));
    const float4 s11 = gVolRaysHalfSrv.Load(int3(h11.x, h11.y, 0));
    const float2 f = saturate(halfPos - float2(h00));
    const float targetSky = centerIsSky ? 1.0f : 0.0f;
    // R108 + Silhouette Anti-Aura: Strict zero sky/foreground weight prevents half-res sky sun-shafts
    // from leaking a bright translucent aura onto foreground avatar silhouettes even when all 4 taps are sky.
    const float w00 = (1.0f - f.x) * (1.0f - f.y) * saturate(1.0f - abs(s00.a - targetSky) * 2.0f);
    const float w10 = f.x * (1.0f - f.y) * saturate(1.0f - abs(s10.a - targetSky) * 2.0f);
    const float w01 = (1.0f - f.x) * f.y * saturate(1.0f - abs(s01.a - targetSky) * 2.0f);
    const float w11 = f.x * f.y * saturate(1.0f - abs(s11.a - targetSky) * 2.0f);
    const float wSum = w00 + w10 + w01 + w11;
    const float3 bilatShaft = (wSum > 1e-4f)
        ? ((s00.rgb * w00 + s10.rgb * w10 + s01.rgb * w01 + s11.rgb * w11) / wSum)
        : (centerIsSky ? bilinearShaft.rgb : float3(0.0f, 0.0f, 0.0f));
    const float3 finalShaft = min(
        lerp(bilatShaft, bilinearShaft.rgb, centerIsSky ? 0.25f : 0.0f),
        float3(2.25f, 2.25f, 2.25f));

    const float4 dst = gWorldHdrUav[fullPx];
    const float3 sanitizedDst = (any(isnan(dst.rgb)) || any(isinf(dst.rgb))) ? float3(0.0f, 0.0f, 0.0f) : max(dst.rgb, 0.0f);
    gWorldHdrUav[fullPx] = float4(sanitizedDst + max(finalShaft, 0.0f), dst.a);
}
)";
    return kNativeVolumetricRaysComputeHlsl;
}

const char* firedodoGetNativeSsgiComputeHlsl() noexcept
{
    static const char* const kNativeSsgiComputeHlsl = R"(
cbuffer SsgiCB : register(b0)
{
    row_major float4x4 uInvViewProj;
    uint   uFullWidth;
    uint   uFullHeight;
    uint   uHalfWidth;
    uint   uHalfHeight;
    float  uRadius;
    float  uBounceIntensity;
    float  uEmissiveBounce;
    float  uMotionScaleX;
    float  uMotionScaleY;
    uint   uReverseZ;
    uint   uFrameIndex;
    uint   uHistoryValid;
};

Texture2D<float>    gDepth           : register(t0);
Texture2D<float4>   gThinGBuffer     : register(t1);
Texture2D<float2>   gVelocity        : register(t2);
Texture2D<float4>   gPrevHdrOrWorld  : register(t3);
Texture2D<float4>   gSsgiRawHalfSrv  : register(t4);
Texture2D<float4>   gSsgiHistorySrv  : register(t5);
SamplerState        gLinearClamp     : register(s0);
RWTexture2D<float4> gHalfOutUav      : register(u0);
RWTexture2D<float4> gWorldHdrUav     : register(u1);

bool isSsgiSkyDepth(float rawD)
{
    return (uReverseZ != 0u) ? (rawD <= 1e-5f) : (rawD >= 0.9999f);
}

float3 ssgiDecodeOctahedral(float2 enc)
{
    float2 f = enc * 2.0f - 1.0f;
    float3 n = float3(f.x, f.y, 1.0f - abs(f.x) - abs(f.y));
    const float t = saturate(-n.z);
    n.xy += float2(n.x >= 0.0f ? -t : t, n.y >= 0.0f ? -t : t);
    return normalize(n);
}

float3 ssgiReconstructCamRelPos(float2 uv, float rawD)
{
    const float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    const float4 h = mul(uInvViewProj, float4(ndc, rawD, 1.0f));
    const float invW = (abs(h.w) > 1e-7f) ? (1.0f / h.w) : 1e7f;
    return h.xyz * invW;
}

float3 ssgiSanitizeHdr(float3 c)
{
    return (any(isnan(c)) || any(isinf(c))) ? float3(0.0f, 0.0f, 0.0f) : max(c, 0.0f);
}

[numthreads(8, 8, 1)]
void CSSsgiTrace(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= uHalfWidth || dtid.y >= uHalfHeight)
    {
        return;
    }
    const float2 uv = (float2(dtid.xy) + 0.5f) / float2(max(uHalfWidth, 1u), max(uHalfHeight, 1u));
    const int2 maxFull = int2(max(int(uFullWidth) - 1, 0), max(int(uFullHeight) - 1, 0));
    const int2 fullPx = clamp(int2(uv * float2(uFullWidth, uFullHeight)), int2(0, 0), maxFull);
    const float centerDepth = gDepth.Load(int3(fullPx, 0));
    if (isSsgiSkyDepth(centerDepth))
    {
        gHalfOutUav[dtid.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    const float3 centerPos = ssgiReconstructCamRelPos(uv, centerDepth);
    const float camDist = length(centerPos);
    const float distFade = 1.0f - smoothstep(42.0f, 75.0f, camDist);
    if (distFade <= 0.005f)
    {
        gHalfOutUav[dtid.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    const float4 centerGbuf = gThinGBuffer.Load(int3(fullPx, 0));
    const float3 centerN = ssgiDecodeOctahedral(centerGbuf.xy);

    const float noiseA = frac(52.9829189f * frac(dot(float2(dtid.xy) + float2(float(uFrameIndex & 15u) * 5.31f, float((uFrameIndex * 7u) & 15u) * 3.73f), float2(0.06711056f, 0.00583715f))));
    const float noiseB = frac(noiseA * 1.6180339f + 0.37f);
    const float baseAngle = noiseA * 6.2831853f;
    const float screenRadius = clamp((uRadius * 0.28f) / max(camDist, 1.5f), 0.025f, 0.22f);

    float3 accumBounce = float3(0.0f, 0.0f, 0.0f);
    float accumWeight = 0.0f;
    static const uint kDirs = 8u;
    static const uint kSteps = 4u;
    [loop]
    for (uint dIdx = 0u; dIdx < kDirs; ++dIdx)
    {
        const float ang = baseAngle + float(dIdx) * (6.2831853f / float(kDirs));
        const float2 dirUv = float2(cos(ang), sin(ang));
        // R83 (B7): Track horizon elevation along each ray direction so occluded surfaces behind
        // walls/pillars cannot leak bounce irradiance through intervening geometry.
        float maxHorizonSin = -0.15f;
        [loop]
        for (uint sIdx = 0u; sIdx < kSteps; ++sIdx)
        {
            const float stepFrac = (float(sIdx) + 0.35f + noiseB * 0.55f) / float(kSteps);
            const float2 sUv = uv + dirUv * (screenRadius * stepFrac * stepFrac);
            if (sUv.x <= 0.002f || sUv.x >= 0.998f || sUv.y <= 0.002f || sUv.y >= 0.998f)
            {
                break;
            }
            const int2 sPx = clamp(int2(sUv * float2(uFullWidth, uFullHeight)), int2(0, 0), maxFull);
            const float sDepth = gDepth.Load(int3(sPx, 0));
            if (isSsgiSkyDepth(sDepth))
            {
                continue;
            }
            const float3 sPos = ssgiReconstructCamRelPos(sUv, sDepth);
            const float3 toSample = sPos - centerPos;
            const float dist = length(toSample);
            if (dist <= 0.04f || dist > uRadius)
            {
                continue;
            }
            const float3 L = toSample / dist;
            const float NdotL = dot(centerN, L);
            if (NdotL <= 0.05f)
            {
                continue;
            }
            const float horizonVis = smoothstep(maxHorizonSin - 0.06f, maxHorizonSin + 0.08f, NdotL);
            maxHorizonSin = max(maxHorizonSin, NdotL);
            if (horizonVis <= 0.02f)
            {
                continue;
            }
            const float3 sN = ssgiDecodeOctahedral(gThinGBuffer.Load(int3(sPx, 0)).xy);
            const float emitFactor = dot(sN, -L);
            if (emitFactor <= 0.05f)
            {
                continue;
            }
            if (dot(centerN, sN) > 0.72f && abs(NdotL) < 0.32f)
            {
                continue;
            }

            const float dNorm = dist / max(uRadius, 0.25f);
            float falloff = (1.0f - dNorm * dNorm);
            falloff = (falloff * falloff) / (1.0f + 1.6f * dist * dist);
            const float2 edge = saturate(min(sUv, 1.0f - sUv) * 10.0f);
            const float weight = NdotL * saturate(emitFactor) * horizonVis * falloff * edge.x * edge.y;

            const float2 sVel = gVelocity.Load(int3(sPx, 0)).xy;
            float2 reprUv = sUv + sVel * float2(uMotionScaleX, uMotionScaleY);
            if (any(isnan(reprUv)) || any(isinf(reprUv)) ||
                reprUv.x < 0.0f || reprUv.x > 1.0f || reprUv.y < 0.0f || reprUv.y > 1.0f)
            {
                reprUv = sUv;
            }
            const float3 rad = ssgiSanitizeHdr(gPrevHdrOrWorld.SampleLevel(gLinearClamp, reprUv, 0.0f).rgb);
            const float lum = dot(rad, float3(0.2126f, 0.7152f, 0.0722f));
            const float3 compressedRad = rad / (1.0f + 0.85f * lum);
            const float maxC = max(rad.r, max(rad.g, rad.b));
            const float minC = min(rad.r, min(rad.g, rad.b));
            const float sat = (maxC > 1e-3f) ? (maxC - minC) / maxC : 0.0f;
            const float emissiveFactor = smoothstep(0.7f, 2.2f, lum) + smoothstep(0.35f, 0.85f, sat) * smoothstep(0.4f, 1.4f, lum);
            const float3 emissiveBoost = rad * clamp(emissiveFactor * uEmissiveBounce * 0.75f, 0.0f, 2.0f);

            accumBounce += (compressedRad + emissiveBoost) * weight;
            accumWeight += weight;
        }
    }

    if (accumWeight <= 1e-4f)
    {
        gHalfOutUav[dtid.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    const float coverage = min(accumWeight * 1.65f, 1.0f);
    float3 bounceIrradiance = (accumBounce / accumWeight) * coverage;
    const float maxClamp = 0.85f + 0.65f * clamp(uEmissiveBounce, 0.0f, 2.5f);
    bounceIrradiance = clamp(bounceIrradiance, 0.0f, maxClamp) * (clamp(uBounceIntensity, 0.0f, 3.0f) * 0.55f * distFade);
    // Pack directional hemisphere occlusion coverage in .a so CSSsgiComposite can subtract
    // the occluded fraction of base ambient/IBL before adding bounce light (energy conservation).
    gHalfOutUav[dtid.xy] = float4(bounceIrradiance, saturate(coverage * distFade));
}
)"
R"(
[numthreads(8, 8, 1)]
void CSSsgiTemporalDenoise(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= uHalfWidth || dtid.y >= uHalfHeight)
    {
        return;
    }
    const int2 halfPx = int2(dtid.xy);
    const float2 uv = (float2(halfPx) + 0.5f) / float2(max(uHalfWidth, 1u), max(uHalfHeight, 1u));
    const int2 maxFull = int2(max(int(uFullWidth) - 1, 0), max(int(uFullHeight) - 1, 0));
    const int2 maxHalf = int2(max(int(uHalfWidth) - 1, 0), max(int(uHalfHeight) - 1, 0));
    const int2 fullPx = clamp(int2(uv * float2(uFullWidth, uFullHeight)), int2(0, 0), maxFull);
    const float centerD = gDepth.Load(int3(fullPx, 0));
    if (isSsgiSkyDepth(centerD))
    {
        gHalfOutUav[halfPx] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    const float centerDist = length(ssgiReconstructCamRelPos(uv, centerD));
    const float3 centerN = ssgiDecodeOctahedral(gThinGBuffer.Load(int3(fullPx, 0)).xy);
    const float invRelDepthScale = 1.0f / max(0.35f, centerDist * 0.08f);

    float4 sumSpatial = float4(0.0f, 0.0f, 0.0f, 0.0f);
    float sumW = 0.0f;
    float4 m1 = float4(0.0f, 0.0f, 0.0f, 0.0f);
    float4 m2 = float4(0.0f, 0.0f, 0.0f, 0.0f);
    [unroll]
    for (int dy = -1; dy <= 1; ++dy)
    {
        [unroll]
        for (int dx = -1; dx <= 1; ++dx)
        {
            const int2 sHalfPx = clamp(halfPx + int2(dx, dy), int2(0, 0), maxHalf);
            const float2 sUv = (float2(sHalfPx) + 0.5f) / float2(max(uHalfWidth, 1u), max(uHalfHeight, 1u));
            const int2 sFullPx = clamp(int2(sUv * float2(uFullWidth, uFullHeight)), int2(0, 0), maxFull);
            const float sD = gDepth.Load(int3(sFullPx, 0));
            const float4 sRaw = gSsgiRawHalfSrv.Load(int3(sHalfPx, 0));
            const float4 sCol = float4(ssgiSanitizeHdr(sRaw.rgb), saturate(sRaw.a));
            m1 += sCol;
            m2 += sCol * sCol;
            if (isSsgiSkyDepth(sD))
            {
                continue;
            }
            const float sDist = length(ssgiReconstructCamRelPos(sUv, sD));
            const float3 sN = ssgiDecodeOctahedral(gThinGBuffer.Load(int3(sFullPx, 0)).xy);
            const float wSpatial = (dx == 0 && dy == 0) ? 1.0f : ((dx == 0 || dy == 0) ? 0.72f : 0.45f);
            const float wDepth = exp(-abs(sDist - centerDist) * invRelDepthScale);
            const float wNormal = pow(saturate(dot(centerN, sN)), 4.0f);
            const float w = wSpatial * wDepth * max(wNormal, (dx == 0 && dy == 0) ? 1.0f : 0.02f);
            sumSpatial += sCol * w;
            sumW += w;
        }
    }
    const float4 centerRaw = gSsgiRawHalfSrv.Load(int3(halfPx, 0));
    const float4 spatialCol = (sumW > 1e-4f)
        ? (sumSpatial / sumW)
        : float4(ssgiSanitizeHdr(centerRaw.rgb), saturate(centerRaw.a));

    const float2 vel = gVelocity.Load(int3(fullPx, 0)).xy;
    const float2 prevUv = uv + vel * float2(uMotionScaleX, uMotionScaleY);
    float4 outBounce = spatialCol;
    if (uHistoryValid != 0u &&
        !any(isnan(prevUv)) && !any(isinf(prevUv)) &&
        prevUv.x >= 0.001f && prevUv.x <= 0.999f &&
        prevUv.y >= 0.001f && prevUv.y <= 0.999f)
    {
        const float4 meanCol = m1 * (1.0f / 9.0f);
        const float4 varCol = max(m2 * (1.0f / 9.0f) - meanCol * meanCol, 0.0f);
        const float4 stdCol = sqrt(varCol);
        const float4 clipMin = max(float4(0.0f, 0.0f, 0.0f, 0.0f), meanCol - 1.50f * stdCol);
        const float4 clipMax = meanCol + 1.50f * stdCol;
        const float4 histRaw = gSsgiHistorySrv.SampleLevel(gLinearClamp, prevUv, 0.0f);
        const float4 histCol = clamp(float4(ssgiSanitizeHdr(histRaw.rgb), saturate(histRaw.a)), clipMin, clipMax);
        const float motionPx = length(vel);
        const float alpha = lerp(0.14f, 0.45f, saturate(motionPx * 0.04f));
        outBounce = lerp(histCol, spatialCol, alpha);
    }
    gHalfOutUav[halfPx] = float4(max(outBounce.rgb, 0.0f), saturate(outBounce.a));
}

[numthreads(8, 8, 1)]
void CSSsgiDownsamplePrevHdr(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= uHalfWidth || dtid.y >= uHalfHeight)
    {
        return;
    }
    const int2 maxFull = int2(max(int(uFullWidth) - 1, 0), max(int(uFullHeight) - 1, 0));
    const int2 basePx = int2(dtid.xy) * 2;
    const float3 c00 = ssgiSanitizeHdr(gPrevHdrOrWorld.Load(int3(clamp(basePx + int2(0, 0), int2(0, 0), maxFull), 0)).rgb);
    const float3 c10 = ssgiSanitizeHdr(gPrevHdrOrWorld.Load(int3(clamp(basePx + int2(1, 0), int2(0, 0), maxFull), 0)).rgb);
    const float3 c01 = ssgiSanitizeHdr(gPrevHdrOrWorld.Load(int3(clamp(basePx + int2(0, 1), int2(0, 0), maxFull), 0)).rgb);
    const float3 c11 = ssgiSanitizeHdr(gPrevHdrOrWorld.Load(int3(clamp(basePx + int2(1, 1), int2(0, 0), maxFull), 0)).rgb);
    // R83 (B7): Karis luma-weighted downsample suppresses specular highlights so diffuse GI avoids specular self-feedback.
    const float w00 = rcp(1.0f + dot(c00, float3(0.2126f, 0.7152f, 0.0722f)));
    const float w10 = rcp(1.0f + dot(c10, float3(0.2126f, 0.7152f, 0.0722f)));
    const float w01 = rcp(1.0f + dot(c01, float3(0.2126f, 0.7152f, 0.0722f)));
    const float w11 = rcp(1.0f + dot(c11, float3(0.2126f, 0.7152f, 0.0722f)));
    const float wSum = max(w00 + w10 + w01 + w11, 1e-5f);
    gHalfOutUav[dtid.xy] = float4((c00 * w00 + c10 * w10 + c01 * w01 + c11 * w11) / wSum, 1.0f);
}

float3 ssgiSrgbToLinearRgb(float3 c)
{
    c = saturate(c);
    const float3 low = c / 12.92f;
    const float3 high = pow(max((c + 0.055f) / 1.055f, 0.0f), 2.4f);
    return float3(
        c.r <= 0.04045f ? low.r : high.r,
        c.g <= 0.04045f ? low.g : high.g,
        c.b <= 0.04045f ? low.b : high.b);
}

[numthreads(8, 8, 1)]
void CSSsgiComposite(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= uFullWidth || dtid.y >= uFullHeight)
    {
        return;
    }
    const int2 fullPx = int2(dtid.xy);
    const float rawD = gDepth.Load(int3(fullPx, 0));
    if (isSsgiSkyDepth(rawD))
    {
        return;
    }
    const float4 centerGbuf = gThinGBuffer.Load(int3(fullPx, 0));
    const float metallic = centerGbuf.a;
    // Planar mirror bucket (0.67) and full metals receive minimal diffuse indirect bounce
    const float diffuseMask = (abs(metallic - 0.67f) < 0.12f) ? 0.0f : saturate(1.0f - metallic);
    if (diffuseMask <= 0.01f)
    {
        return;
    }

    const float2 uv = (float2(fullPx) + 0.5f) / float2(max(uFullWidth, 1u), max(uFullHeight, 1u));
    const float centerDist = length(ssgiReconstructCamRelPos(uv, rawD));
    const float3 centerN = ssgiDecodeOctahedral(centerGbuf.xy);
    const float invRelDepthScale = 1.0f / max(0.30f, centerDist * 0.07f);

    const int2 maxFull = int2(max(int(uFullWidth) - 1, 0), max(int(uFullHeight) - 1, 0));
    const int2 maxHalf = int2(max(int(uHalfWidth) - 1, 0), max(int(uHalfHeight) - 1, 0));
    const int2 baseHalf = clamp(int2(floor(uv * float2(uHalfWidth, uHalfHeight) - 0.5f)), int2(0, 0), maxHalf);

    float4 accumCol = float4(0.0f, 0.0f, 0.0f, 0.0f);
    float accumW = 0.0f;
    [unroll]
    for (int dy = -1; dy <= 1; ++dy)
    {
        [unroll]
        for (int dx = -1; dx <= 1; ++dx)
        {
            const int2 hPx = clamp(baseHalf + int2(dx, dy), int2(0, 0), maxHalf);
            const float2 hUv = (float2(hPx) + 0.5f) / float2(max(uHalfWidth, 1u), max(uHalfHeight, 1u));
            const int2 hFullPx = clamp(int2(hUv * float2(uFullWidth, uFullHeight)), int2(0, 0), maxFull);
            const float hD = gDepth.Load(int3(hFullPx, 0));
            if (isSsgiSkyDepth(hD))
            {
                continue;
            }
            const float hDist = length(ssgiReconstructCamRelPos(hUv, hD));
            const float3 hN = ssgiDecodeOctahedral(gThinGBuffer.Load(int3(hFullPx, 0)).xy);
            const float wSpatial = (dx == 0 && dy == 0) ? 1.0f : ((dx == 0 || dy == 0) ? 0.65f : 0.40f);
            const float wDepth = exp(-abs(hDist - centerDist) * invRelDepthScale);
            const float wNormal = pow(saturate(dot(centerN, hN)), 4.0f);
            const float w = wSpatial * wDepth * wNormal;
            if (w > 1e-4f)
            {
                const float4 hRaw = gSsgiRawHalfSrv.Load(int3(hPx, 0));
                accumCol += float4(ssgiSanitizeHdr(hRaw.rgb), saturate(hRaw.a)) * w;
                accumW += w;
            }
        }
    }

    const float4 fallbackSample = gSsgiRawHalfSrv.SampleLevel(gLinearClamp, uv, 0.0f);
    const float4 sampledRgba = (accumW > 1e-4f)
        ? (accumCol / accumW)
        : float4(ssgiSanitizeHdr(fallbackSample.rgb), saturate(fallbackSample.a));
    const float3 sampledBounce = sampledRgba.rgb;
    const float sampledCov = saturate(sampledRgba.a);
    const float4 dst = gWorldHdrUav[fullPx];
    const float3 sanitizedDst = ssgiSanitizeHdr(dst.rgb);
    // R81 (B6) + R83 (B7): Preserve foreground transparent alpha/water/particles (t3), and multiply
    // indirect diffuse bounce by the true prepass primary linear albedo (t5) so pure black surfaces
    // (black latex, black legacy cubes/tiles) stay deep black instead of lifting into grey fog.
    const float alphaOverlay = saturate(gPrevHdrOrWorld.Load(int3(fullPx, 0)).r);
    const float opaqueKeep = saturate(1.0f - alphaOverlay);
    const float4 primAlbSample = gSsgiHistorySrv.Load(int3(fullPx, 0));
    const uint primFlags8 = uint(primAlbSample.a * 255.0f + 0.5f);
    const bool hasValidPrimaryAlbedo = ((primFlags8 & 1u) != 0u);
    const bool isUnlitFullbright = hasValidPrimaryAlbedo &&
        ((primFlags8 & 2u) == 0u) && ((primFlags8 & 32u) != 0u) && ((primFlags8 >> 6u) == 3u);
    if (isUnlitFullbright)
    {
        return;
    }
    float3 diffuseAlbedoLin;
    if (hasValidPrimaryAlbedo)
    {
        diffuseAlbedoLin = ssgiSrgbToLinearRgb(primAlbSample.rgb);
    }
    else
    {
        const float dstLuma = dot(sanitizedDst, float3(0.2126f, 0.7152f, 0.0722f));
        const float3 dstChroma = (dstLuma > 1e-4f)
            ? clamp(sanitizedDst / max(dstLuma, 1e-4f), float3(0.25f, 0.25f, 0.25f), float3(1.85f, 1.85f, 1.85f))
            : float3(1.0f, 1.0f, 1.0f);
        const float litReflectance = saturate(dstLuma / (dstLuma + 0.18f)) * 0.55f;
        diffuseAlbedoLin = clamp(dstChroma * litReflectance, float3(0.0f, 0.0f, 0.0f), float3(0.80f, 0.80f, 0.80f));
    }
    const float3 bounce = min(max(sampledBounce * diffuseMask * diffuseAlbedoLin * opaqueKeep, 0.0f), float3(1.5f, 1.5f, 1.5f));
    // Energy conservation in corners: replace the occluded hemisphere fraction of base ambient/IBL
    // rather than stacking bounce light additively on top of full unoccluded room ambient.
    const float bounceLuma = dot(bounce, float3(0.2126f, 0.7152f, 0.0722f));
    const float dstLuma = dot(sanitizedDst, float3(0.2126f, 0.7152f, 0.0722f));
    const float occlFrac = saturate(sampledCov * 0.52f) * opaqueKeep * diffuseMask;
    const float maxSubLuma = max(bounceLuma * 1.28f, dstLuma * (occlFrac * 0.30f));
    const float subFrac = (dstLuma > 1e-5f) ? min(occlFrac, maxSubLuma / dstLuma) : 0.0f;
    gWorldHdrUav[fullPx] = float4(max(sanitizedDst * (1.0f - subFrac), 0.0f) + bounce, dst.a);
}
)";
    return kNativeSsgiComputeHlsl;
}

const char* firedodoGetNativeSsrMinHiZComputeHlsl() noexcept
{
    static const char* const kNativeSsrMinHiZComputeHlsl = R"(
cbuffer SsrHiZCB : register(b0)
{
    uint uFullWidth;
    uint uFullHeight;
    uint uHiZWidth;
    uint uHiZHeight;
    uint uReverseZ;
    uint uPad0;
    uint uPad1;
    uint uPad2;
};

Texture2D<float>   gDepth      : register(t0);
RWTexture2D<float> gMinHiZMip0 : register(u0);
RWTexture2D<float> gMinHiZMip1 : register(u1);
RWTexture2D<float> gMinHiZMip2 : register(u2);
RWTexture2D<float> gMinHiZMip3 : register(u3);

groupshared float sMinHiZ[8][8];

float ssrClosestZ(float a, float b)
{
    return (uReverseZ != 0u) ? max(a, b) : min(a, b);
}

// R96 (B8): Single-pass SPD-style 4-mip closest-Z Hi-Z pyramid builder for SSR.
// uHiZWidth/Height are aligned to multiples of 8 so mip 0..3 (2x2, 4x4, 8x8, 16x16 full-res)
// divide evenly with zero odd-tail coverage gaps and zero inter-mip barriers.
[numthreads(8, 8, 1)]
void CSSsrBuildMinHiZ(
    uint3 groupId : SV_GroupID,
    uint3 gtid    : SV_GroupThreadID,
    uint3 dtid    : SV_DispatchThreadID)
{
    const int2 maxFull = int2(max(int(uFullWidth) - 1, 0), max(int(uFullHeight) - 1, 0));
    const int2 base = int2(dtid.xy) * 2;
    const float d00 = gDepth.Load(int3(clamp(base + int2(0, 0), int2(0, 0), maxFull), 0));
    const float d10 = gDepth.Load(int3(clamp(base + int2(1, 0), int2(0, 0), maxFull), 0));
    const float d01 = gDepth.Load(int3(clamp(base + int2(0, 1), int2(0, 0), maxFull), 0));
    const float d11 = gDepth.Load(int3(clamp(base + int2(1, 1), int2(0, 0), maxFull), 0));
    const float m0 = ssrClosestZ(ssrClosestZ(d00, d10), ssrClosestZ(d01, d11));
    sMinHiZ[gtid.y][gtid.x] = m0;
    if (dtid.x < uHiZWidth && dtid.y < uHiZHeight)
    {
        gMinHiZMip0[dtid.xy] = m0;
    }
    GroupMemoryBarrierWithGroupSync();

    if (gtid.x < 4u && gtid.y < 4u)
    {
        const uint sx = gtid.x * 2u;
        const uint sy = gtid.y * 2u;
        const float m1 = ssrClosestZ(
            ssrClosestZ(sMinHiZ[sy][sx], sMinHiZ[sy][sx + 1u]),
            ssrClosestZ(sMinHiZ[sy + 1u][sx], sMinHiZ[sy + 1u][sx + 1u]));
        sMinHiZ[gtid.y][gtid.x] = m1;
        const uint2 p1 = groupId.xy * 4u + gtid.xy;
        if (p1.x < (uHiZWidth >> 1u) && p1.y < (uHiZHeight >> 1u))
        {
            gMinHiZMip1[p1] = m1;
        }
    }
    GroupMemoryBarrierWithGroupSync();

    if (gtid.x < 2u && gtid.y < 2u)
    {
        const uint sx = gtid.x * 2u;
        const uint sy = gtid.y * 2u;
        const float m2 = ssrClosestZ(
            ssrClosestZ(sMinHiZ[sy][sx], sMinHiZ[sy][sx + 1u]),
            ssrClosestZ(sMinHiZ[sy + 1u][sx], sMinHiZ[sy + 1u][sx + 1u]));
        sMinHiZ[gtid.y][gtid.x] = m2;
        const uint2 p2 = groupId.xy * 2u + gtid.xy;
        if (p2.x < (uHiZWidth >> 2u) && p2.y < (uHiZHeight >> 2u))
        {
            gMinHiZMip2[p2] = m2;
        }
    }
    GroupMemoryBarrierWithGroupSync();

    if (gtid.x == 0u && gtid.y == 0u)
    {
        const float m3 = ssrClosestZ(
            ssrClosestZ(sMinHiZ[0][0], sMinHiZ[0][1]),
            ssrClosestZ(sMinHiZ[1][0], sMinHiZ[1][1]));
        if (groupId.x < (uHiZWidth >> 3u) && groupId.y < (uHiZHeight >> 3u))
        {
            gMinHiZMip3[groupId.xy] = m3;
        }
    }
}
)";
    return kNativeSsrMinHiZComputeHlsl;
}

const char* firedodoGetNativeSsrComputeHlsl() noexcept
{
    static const char* const kNativeSsrComputeHlsl = R"(
cbuffer SsrCB : register(b0)
{
    row_major float4x4 uInvViewProj;
    row_major float4x4 uViewProj;
    uint   uFullWidth;
    uint   uFullHeight;
    uint   uHalfWidth;
    uint   uHalfHeight;
    float  uMaxRoughness;
    float  uMaxDistance;
    float  uThickness;
    uint   uReverseZ;
    uint   uHiZWidth;
    uint   uHiZHeight;
    uint   uHiZMipCount;
    uint   uFlags; // bit0=hasHiZ, bit1=hasTemporalHistory, bit2=hasVelocity, bit3=dxrHybridRoughComplement
    float  uMotionScaleX;
    float  uMotionScaleY;
    uint   uFrameIndex;
    float  uDxrRoughCut;
};

Texture2D<float>    gDepth        : register(t0);
Texture2D<float4>   gThinGBuffer  : register(t1);
Texture2D<float4>   gWorldHdrSrv  : register(t2);
Texture2D<float4>   gSsrHalfSrv   : register(t3);
Texture2D<float>    gMinHiZ       : register(t4);
Texture2D<float2>   gVelocity     : register(t5);
Texture2D<float4>   gSsrPrevHist  : register(t6);
SamplerState        gLinearClamp  : register(s0);
RWTexture2D<float4> gSsrHalfUav   : register(u0);
RWTexture2D<float4> gWorldHdrUav  : register(u1);

bool isSsrSkyDepth(float rawD)
{
    return (uReverseZ != 0u) ? (rawD <= 1e-5f) : (rawD >= 0.9999f);
}

float3 ssrDecodeOctahedral(float2 enc)
{
    float2 f = enc * 2.0f - 1.0f;
    float3 n = float3(f.x, f.y, 1.0f - abs(f.x) - abs(f.y));
    const float t = saturate(-n.z);
    n.xy += float2(n.x >= 0.0f ? -t : t, n.y >= 0.0f ? -t : t);
    return normalize(n);
}

float3 ssrReconstructCamRel(float2 uv, float rawD)
{
    const float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    const float4 h = mul(uInvViewProj, float4(ndc, rawD, 1.0f));
    const float invW = (abs(h.w) > 1e-7f) ? (1.0f / h.w) : 1e7f;
    return h.xyz * invW;
}

float3 ssrSanitize(float3 c)
{
    return (any(isnan(c)) || any(isinf(c))) ? float3(0.0f, 0.0f, 0.0f) : max(c, 0.0f);
}

[numthreads(8, 8, 1)]
void CSSsrTrace(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= uHalfWidth || dtid.y >= uHalfHeight)
    {
        return;
    }
    const float2 uv = (float2(dtid.xy) + 0.5f) / float2(max(uHalfWidth, 1u), max(uHalfHeight, 1u));
    const int2 maxFull = int2(max(int(uFullWidth) - 1, 0), max(int(uFullHeight) - 1, 0));
    const int2 fullPx = clamp(int2(uv * float2(uFullWidth, uFullHeight)), int2(0, 0), maxFull);
    const float rawD = gDepth.Load(int3(fullPx, 0));
    if (isSsrSkyDepth(rawD))
    {
        gSsrHalfUav[dtid.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }
    const float4 gbuf = gThinGBuffer.Load(int3(fullPx, 0));
    const float roughness = gbuf.z;
    const float metallic = gbuf.w;
    if (roughness > uMaxRoughness || abs(metallic - 0.67f) < 0.12f)
    {
        gSsrHalfUav[dtid.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }
    // R152: In DXR Hybrid mode (bit 3), DXR reflections own smooth mirrors & glossy surfaces below effDxrCut;
    // Hi-Z SSR only traces semi-glossy surfaces above effDxrCut (e.g. 0.18..0.55 dielectric floors/wood/leather).
    if ((uFlags & 8u) != 0u)
    {
        const float dxrCut = (uDxrRoughCut > 0.01f) ? uDxrRoughCut : 0.35f;
        const float effDxrCut = lerp(min(dxrCut, 0.18f), dxrCut, metallic);
        if (roughness < effDxrCut - 0.015f)
        {
            gSsrHalfUav[dtid.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
            return;
        }
    }

    const float3 N = ssrDecodeOctahedral(gbuf.xy);
    const float3 posCamRel = ssrReconstructCamRel(uv, rawD);
    const float camDist = length(posCamRel);
    if (camDist <= 1e-3f)
    {
        gSsrHalfUav[dtid.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }
    const float3 V = -posCamRel / camDist;
    // R96 (B8): Frame-rotating IGN jitter when temporal stabilization is active so rough cones converge smoothly.
    const float2 temporalShift = ((uFlags & 2u) != 0u)
        ? float2(float(uFrameIndex & 15u) * 5.588238f, float((uFrameIndex * 7u) & 15u) * 3.732051f)
        : float2(0.0f, 0.0f);
    const float jitter = frac(52.9829189f * frac(dot(float2(dtid.xy) + temporalShift, float2(0.06711056f, 0.00583715f))));
    const float jitter2 = frac(jitter * 1.6180339f + 0.27f);
    // R83 (B8): Roughness-driven glossy cone perturbation for non-mirror surfaces.
    float3 R = normalize(reflect(-V, N));
    if (roughness > 0.06f)
    {
        const float3 upRef = (abs(N.z) < 0.999f) ? float3(0.0f, 0.0f, 1.0f) : float3(1.0f, 0.0f, 0.0f);
        const float3 T = normalize(cross(upRef, N));
        const float3 B = cross(N, T);
        const float coneAng = roughness * roughness * 0.45f * sqrt(jitter);
        const float phi = 6.2831853f * jitter2;
        float sP = 0.0f; float cP = 1.0f;
        sincos(phi, sP, cP);
        const float3 roughN = normalize(N + (T * cP + B * sP) * coneAng);
        const float3 candR = normalize(reflect(-V, roughN));
        if (dot(candR, N) > 0.03f)
        {
            R = candR;
        }
    }

    const float3 rayOrigin = posCamRel + N * max(0.03f, camDist * 0.002f);
    const float maxDist = min(max(uMaxDistance, 4.0f), max(camDist * 1.65f + 18.0f, 18.0f));
    const float2 fullDims = float2(max(float(uFullWidth), 1.0f), max(float(uFullHeight), 1.0f));
    const float2 invFullDims = 1.0f / fullDims;

    bool hit = false;
    float2 hitUv = float2(0.0f, 0.0f);
    float hitDist3d = 0.0f;
    bool usedHiZ = false;

    // R96 (B8): Hi-Z accelerated hierarchical screen-space traversal over 4-mip closest-Z pyramid.
    if (((uFlags & 1u) != 0u) && uHiZMipCount >= 1u && uHiZWidth >= 8u && uHiZHeight >= 8u)
    {
        const float4 clip0 = mul(uViewProj, float4(rayOrigin, 1.0f));
        float3 rayEnd = rayOrigin + R * maxDist;
        float4 clip1 = mul(uViewProj, float4(rayEnd, 1.0f));
        if (clip0.w > 1e-4f)
        {
            if (clip1.w <= 0.05f)
            {
                const float tClip = saturate((clip0.w - 0.05f) / max(clip0.w - clip1.w, 1e-5f));
                rayEnd = rayOrigin + R * (maxDist * max(tClip, 0.01f));
                clip1 = mul(uViewProj, float4(rayEnd, 1.0f));
            }
            if (clip1.w > 1e-4f)
            {
                const float3 ndc0 = clip0.xyz / clip0.w;
                const float3 ndc1 = clip1.xyz / clip1.w;
                const float3 ss0 = float3((0.5f + 0.5f * ndc0.x) * fullDims.x, (0.5f - 0.5f * ndc0.y) * fullDims.y, ndc0.z);
                const float3 ss1 = float3((0.5f + 0.5f * ndc1.x) * fullDims.x, (0.5f - 0.5f * ndc1.y) * fullDims.y, ndc1.z);
                const float3 ssDelta = ss1 - ss0;
                const float ssLenPx = length(ssDelta.xy);
                if (ssLenPx >= 2.0f)
                {
                    usedHiZ = true;
                    const float invDx = (abs(ssDelta.x) > 1e-4f) ? (1.0f / ssDelta.x) : 1e9f;
                    const float invDy = (abs(ssDelta.y) > 1e-4f) ? (1.0f / ssDelta.y) : 1e9f;
                    const float epsS = 0.05f / ssLenPx;
                    const int maxMip = int(min(uHiZMipCount, 4u)) - 1;
                    float s = min((1.25f + jitter * 1.25f) / ssLenPx, 0.25f);
                    float prevS = 0.0f;
                    float hitS = s;
                    float prevHitS = 0.0f;
                    int mip = 0;

                    [loop]
                    for (uint iter = 0u; iter < 56u; ++iter)
                    {
                        if (s >= 1.0f)
                        {
                            break;
                        }
                        const float3 curSs = ss0 + ssDelta * s;
                        if (curSs.x < 1.0f || curSs.x >= fullDims.x - 1.0f || curSs.y < 1.0f || curSs.y >= fullDims.y - 1.0f)
                        {
                            break;
                        }
                        const float cellPx = float(2u << uint(mip));
                        const int2 mipDim = int2(max(int(uHiZWidth >> uint(mip)), 1), max(int(uHiZHeight >> uint(mip)), 1));
                        const int2 cellCoord = clamp(int2(floor(curSs.xy / cellPx)), int2(0, 0), mipDim - int2(1, 1));
                        const float hiZD = gMinHiZ.Load(int3(cellCoord, mip));

                        const float nextEdgeX = (ssDelta.x >= 0.0f) ? (float(cellCoord.x + 1) * cellPx) : (float(cellCoord.x) * cellPx);
                        const float nextEdgeY = (ssDelta.y >= 0.0f) ? (float(cellCoord.y + 1) * cellPx) : (float(cellCoord.y) * cellPx);
                        const float sx = (abs(ssDelta.x) > 1e-4f) ? ((nextEdgeX - ss0.x) * invDx) : 2.0f;
                        const float sy = (abs(ssDelta.y) > 1e-4f) ? ((nextEdgeY - ss0.y) * invDy) : 2.0f;
                        const float nextS = max(min(sx, sy) + epsS, s + epsS);
                        const float clampedNextS = min(nextS, 1.0f);
                        const float zExit = ss0.z + ssDelta.z * clampedNextS;
                        const float rayDeepZ = (uReverseZ != 0u) ? min(curSs.z, zExit) : max(curSs.z, zExit);
                        const bool cellHitCandidate = (uReverseZ != 0u) ? (rayDeepZ < hiZD) : (rayDeepZ > hiZD);

                        if (!cellHitCandidate)
                        {
                            prevS = s;
                            s = nextS;
                            mip = min(mip + 1, maxMip);
                        }
                        else if (mip > 0)
                        {
                            mip -= 1;
                        }
                        else
                        {
                            const bool entryBehind = (uReverseZ != 0u) ? (curSs.z < hiZD) : (curSs.z > hiZD);
                            const float testS = entryBehind ? s : clampedNextS;
                            const float3 testSs = ss0 + ssDelta * testS;
                            const float2 testUv = testSs.xy * invFullDims;
                            if (testUv.x > 0.001f && testUv.x < 0.999f && testUv.y > 0.001f && testUv.y < 0.999f)
                            {
                                const int2 sPx = clamp(int2(testSs.xy), int2(0, 0), maxFull);
                                const float sceneD = gDepth.Load(int3(sPx, 0));
                                if (!isSsrSkyDepth(sceneD))
                                {
                                    const float3 rayPos = ssrReconstructCamRel(testUv, testSs.z);
                                    const float3 scenePos = ssrReconstructCamRel(testUv, sceneD);
                                    const float depthGap = length(rayPos) - length(scenePos);
                                    const float3 prevPos = ssrReconstructCamRel((ss0 + ssDelta * prevS).xy * invFullDims, (ss0 + ssDelta * prevS).z);
                                    const float localStep3d = max(length(rayPos - prevPos), 0.04f);
                                    const float thickTol = max(uThickness * 0.75f, 0.16f) + localStep3d * 0.65f;
                                    if (depthGap > 0.015f && depthGap < thickTol)
                                    {
                                        hit = true;
                                        hitUv = testUv;
                                        hitS = testS;
                                        prevHitS = prevS;
                                        hitDist3d = length(rayPos - rayOrigin);
                                        break;
                                    }
                                }
                            }
                            prevS = s;
                            s = nextS;
                        }
                    }

                    // 4-step screen-space binary refinement for pixel-accurate reflection contact
                    if (hit)
                    {
                        float loS = prevHitS;
                        float hiS = hitS;
                        [unroll]
                        for (uint r = 0u; r < 4u; ++r)
                        {
                            const float midS = 0.5f * (loS + hiS);
                            const float3 mSs = ss0 + ssDelta * midS;
                            const float2 mUv = mSs.xy * invFullDims;
                            if (mUv.x > 0.001f && mUv.x < 0.999f && mUv.y > 0.001f && mUv.y < 0.999f)
                            {
                                const int2 mPx = clamp(int2(mSs.xy), int2(0, 0), maxFull);
                                const float md = gDepth.Load(int3(mPx, 0));
                                const float3 mRayPos = ssrReconstructCamRel(mUv, mSs.z);
                                if (!isSsrSkyDepth(md) && length(mRayPos) > length(ssrReconstructCamRel(mUv, md)))
                                {
                                    hiS = midS;
                                    hitUv = mUv;
                                    hitDist3d = length(mRayPos - rayOrigin);
                                }
                                else
                                {
                                    loS = midS;
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // Fallback exponential march when Hi-Z is unavailable or ray is nearly perpendicular to screen plane.
)"
R"(    if (!usedHiZ)
    {
        static const uint kSteps = 32u;
        float prevT = 0.0f;
        float currT = 0.0f;
        [loop]
        for (uint i = 1u; i <= kSteps; ++i)
        {
            const float uStep = saturate((float(i) - 0.35f + jitter * 0.65f) / float(kSteps));
            currT = maxDist * pow(uStep, 1.45f);
            const float localStep = max(currT - prevT, 0.04f);
            const float3 p = rayOrigin + R * currT;
            const float4 clipP = mul(uViewProj, float4(p, 1.0f));
            if (clipP.w <= 1e-4f)
            {
                break;
            }
            const float3 ndcP = clipP.xyz / clipP.w;
            const float2 sUv = float2(0.5f + 0.5f * ndcP.x, 0.5f - 0.5f * ndcP.y);
            if (sUv.x <= 0.001f || sUv.x >= 0.999f || sUv.y <= 0.001f || sUv.y >= 0.999f)
            {
                break;
            }
            const int2 sPx = clamp(int2(sUv * fullDims), int2(0, 0), maxFull);
            const float sceneD = gDepth.Load(int3(sPx, 0));
            if (!isSsrSkyDepth(sceneD))
            {
                const float3 scenePos = ssrReconstructCamRel(sUv, sceneD);
                const float depthGap = length(p) - length(scenePos);
                const float thickTol = max(uThickness * 0.75f, 0.16f) + localStep * 0.60f;
                if (depthGap > 0.015f && depthGap < thickTol)
                {
                    hit = true;
                    hitUv = sUv;
                    hitDist3d = currT;
                    break;
                }
            }
            prevT = currT;
        }
        if (hit)
        {
            float lo = prevT;
            float hi = currT;
            [unroll]
            for (uint r = 0u; r < 4u; ++r)
            {
                const float mid = 0.5f * (lo + hi);
                const float3 pm = rayOrigin + R * mid;
                const float4 cm = mul(uViewProj, float4(pm, 1.0f));
                if (cm.w > 1e-4f)
                {
                    const float2 mNdc = cm.xy / cm.w;
                    const float2 mUv = float2(0.5f + 0.5f * mNdc.x, 0.5f - 0.5f * mNdc.y);
                    if (mUv.x > 0.001f && mUv.x < 0.999f && mUv.y > 0.001f && mUv.y < 0.999f)
                    {
                        const int2 mPx = clamp(int2(mUv * fullDims), int2(0, 0), maxFull);
                        const float md = gDepth.Load(int3(mPx, 0));
                        if (!isSsrSkyDepth(md) && length(pm) > length(ssrReconstructCamRel(mUv, md)))
                        {
                            hi = mid;
                            hitUv = mUv;
                            hitDist3d = hi;
                        }
                        else
                        {
                            lo = mid;
                        }
                    }
                }
            }
        }
    }

    if (!hit)
    {
        gSsrHalfUav[dtid.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    const float2 edge = smoothstep(0.0f, 0.06f, hitUv) * (1.0f - smoothstep(0.94f, 1.0f, hitUv));
    const float roughWeight = saturate(1.0f - roughness / max(uMaxRoughness, 0.05f));
    const float NdotV = saturate(dot(N, V));
    // Physically-based dielectric F0=0.04 keeps flat straight-on black cubes/latex deep black while
    // Schlick grazing Fresnel (1 - NdotV)^5 delivers crisp room reflections along curved grazing flanks.
    const float f0 = lerp(0.04f, 0.88f, metallic);
    const float fresnel = f0 + (1.0f - f0) * pow(1.0f - NdotV, 5.0f);
    const float confidence = saturate(edge.x * edge.y * roughWeight * fresnel * lerp(0.68f, 0.90f, metallic));
    // Keep mirror-smooth surfaces (roughness <= 0.06) razor-sharp; prefilter only rougher cones.
    const float blurPx = max(0.0f, roughness - 0.06f) * clamp(hitDist3d * 0.55f, 0.5f, 5.0f);
    const float2 blurUv = blurPx * invFullDims;
    float3 hitHdr = ssrSanitize(gWorldHdrSrv.SampleLevel(gLinearClamp, hitUv, 0.0f).rgb);
    if (blurPx > 0.35f)
    {
        const float3 b0 = ssrSanitize(gWorldHdrSrv.SampleLevel(gLinearClamp, clamp(hitUv + float2( blurUv.x, 0.0f), 0.001f, 0.999f), 0.0f).rgb);
        const float3 b1 = ssrSanitize(gWorldHdrSrv.SampleLevel(gLinearClamp, clamp(hitUv + float2(-blurUv.x, 0.0f), 0.001f, 0.999f), 0.0f).rgb);
        const float3 b2 = ssrSanitize(gWorldHdrSrv.SampleLevel(gLinearClamp, clamp(hitUv + float2(0.0f,  blurUv.y), 0.001f, 0.999f), 0.0f).rgb);
        const float3 b3 = ssrSanitize(gWorldHdrSrv.SampleLevel(gLinearClamp, clamp(hitUv + float2(0.0f, -blurUv.y), 0.001f, 0.999f), 0.0f).rgb);
        hitHdr = hitHdr * 0.36f + (b0 + b1 + b2 + b3) * 0.16f;
    }
    gSsrHalfUav[dtid.xy] = float4(min(hitHdr, float3(6.0f, 6.0f, 6.0f)), confidence);
}
)"
R"(
// R96 (B8): 3x3 depth-aware neighborhood variance-clipped temporal stabilization for SSR.
// Eliminates glossy cone shimmer while preventing ghosting trails on camera/object motion.
[numthreads(8, 8, 1)]
void CSSsrTemporalResolve(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= uHalfWidth || dtid.y >= uHalfHeight)
    {
        return;
    }
    const int2 halfPx = int2(dtid.xy);
    const int2 maxHalf = int2(max(int(uHalfWidth) - 1, 0), max(int(uHalfHeight) - 1, 0));
    const int2 maxFull = int2(max(int(uFullWidth) - 1, 0), max(int(uFullHeight) - 1, 0));
    const float2 uv = (float2(halfPx) + 0.5f) / float2(max(uHalfWidth, 1u), max(uHalfHeight, 1u));
    const int2 fullPx = clamp(int2(uv * float2(uFullWidth, uFullHeight)), int2(0, 0), maxFull);
    const float rawD = gDepth.Load(int3(fullPx, 0));
    if (isSsrSkyDepth(rawD))
    {
        gSsrHalfUav[halfPx] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    const float4 currRaw = gSsrHalfSrv.Load(int3(halfPx, 0));
    const float3 currRgb = ssrSanitize(currRaw.rgb);
    const float currConf = saturate(currRaw.a);
    if (((uFlags & 2u) == 0u) || ((uFlags & 4u) == 0u))
    {
        gSsrHalfUav[halfPx] = float4(currRgb, currConf);
        return;
    }

    const float4 thinG = gThinGBuffer.Load(int3(fullPx, 0));
    const float roughness = saturate(thinG.z);
    const float centerDist = length(ssrReconstructCamRel(uv, rawD));
    const float depthTol = max(0.35f, centerDist * 0.08f);

    const float2 velPx = gVelocity.Load(int3(fullPx, 0)).xy;
    float3 m1 = currRgb;
    float3 m2 = currRgb * currRgb;
    float minConf = currConf;
    float maxConf = currConf;
    float wSum = 1.0f;
    float velDiffMax = 0.0f;
    uint depthRejectedNbs = 0u;
    [unroll]
    for (int oy = -1; oy <= 1; ++oy)
    {
        [unroll]
        for (int ox = -1; ox <= 1; ++ox)
        {
            if (ox == 0 && oy == 0)
            {
                continue;
            }
            const int2 nHalf = clamp(halfPx + int2(ox, oy), int2(0, 0), maxHalf);
            const float2 nUv = (float2(nHalf) + 0.5f) / float2(max(uHalfWidth, 1u), max(uHalfHeight, 1u));
            const int2 nFull = clamp(int2(nUv * float2(uFullWidth, uFullHeight)), int2(0, 0), maxFull);
            const float2 nVel = gVelocity.Load(int3(nFull, 0)).xy;
            velDiffMax = max(velDiffMax, length(nVel - velPx));
            const float nRawD = gDepth.Load(int3(nFull, 0));
            if (isSsrSkyDepth(nRawD))
            {
                ++depthRejectedNbs;
                continue;
            }
            const float nDist = length(ssrReconstructCamRel(nUv, nRawD));
            if (abs(nDist - centerDist) > depthTol)
            {
                ++depthRejectedNbs;
                continue;
            }
            const float4 nSample = gSsrHalfSrv.Load(int3(nHalf, 0));
            const float3 nRgb = ssrSanitize(nSample.rgb);
            const float nConf = saturate(nSample.a);
            m1 += nRgb;
            m2 += nRgb * nRgb;
            minConf = min(minConf, nConf);
            maxConf = max(maxConf, nConf);
            wSum += 1.0f;
        }
    }

    const float2 prevUv = uv + velPx * float2(uMotionScaleX, uMotionScaleY);
    if (any(isnan(prevUv)) || any(isinf(prevUv)) ||
        prevUv.x <= 0.002f || prevUv.x >= 0.998f || prevUv.y <= 0.002f || prevUv.y >= 0.998f)
    {
        gSsrHalfUav[halfPx] = float4(currRgb, currConf);
        return;
    }

    const float4 prevSample = gSsrPrevHist.SampleLevel(gLinearClamp, prevUv, 0.0f);
    const float3 prevRgbRaw = ssrSanitize(prevSample.rgb);
    const float prevConfRaw = saturate(prevSample.a);
    if (prevConfRaw <= 1e-4f)
    {
        gSsrHalfUav[halfPx] = float4(currRgb, currConf);
        return;
    }

    const float invW = 1.0f / max(wSum, 1.0f);
    const float3 meanRgb = m1 * invW;
    const float3 varRgb = max(m2 * invW - meanRgb * meanRgb, float3(0.0f, 0.0f, 0.0f));
    const float3 stdRgb = sqrt(varRgb);
    const float gamma = lerp(1.15f, 1.75f, saturate(roughness * 2.2f));
    const float3 clampedPrevRgb = clamp(prevRgbRaw, max(meanRgb - stdRgb * gamma, float3(0.0f, 0.0f, 0.0f)), meanRgb + stdRgb * gamma);
    const float clampedPrevConf = clamp(prevConfRaw, minConf * 0.5f, maxConf);

    const float motionPx = length(velPx);
    // Reject stale SSR reflection history across moving foreground/background silhouettes so walking avatars
    // never leave or wear a translucent reflection aura around their perimeter.
    float silHistoryKeep = 1.0f - smoothstep(2.0f, 7.0f, velDiffMax);
    if (depthRejectedNbs > 0u && motionPx > 1.0f)
    {
        silHistoryKeep *= saturate(1.0f - float(depthRejectedNbs) * 0.25f);
    }
    const float motionBoost = smoothstep(0.75f, 10.0f, motionPx) * 0.52f;
    const float baseAlpha = lerp(0.26f, 0.12f, saturate(roughness * 2.5f));
    const float alpha = lerp(1.0f, clamp(baseAlpha + motionBoost, 0.10f, 0.82f), silHistoryKeep);

    // Preserve chroma cleanly when static, but never resurrect stale previous reflections on moving silhouettes.
    const float missKeep = silHistoryKeep * (1.0f - smoothstep(1.0f, 4.0f, motionPx));
    const float3 outRgb = (currConf <= 1e-3f)
        ? (clampedPrevRgb * missKeep)
        : lerp(clampedPrevRgb, currRgb, alpha);
    const float outConf = (currConf <= 1e-3f)
        ? (clampedPrevConf * missKeep)
        : lerp(clampedPrevConf, currConf, alpha);
    gSsrHalfUav[halfPx] = float4(min(outRgb, float3(6.0f, 6.0f, 6.0f)), saturate(outConf));
}

[numthreads(8, 8, 1)]
void CSSsrComposite(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= uFullWidth || dtid.y >= uFullHeight)
    {
        return;
    }
    const int2 fullPx = int2(dtid.xy);
    const float rawD = gDepth.Load(int3(fullPx, 0));
    if (isSsrSkyDepth(rawD))
    {
        return;
    }
    const float2 uv = (float2(fullPx) + 0.5f) / float2(max(uFullWidth, 1u), max(uFullHeight, 1u));
    // Depth-aware 2x2 bilateral upsample prevents half-res background SSR from bleeding a translucent halo
    // onto foreground walking avatars (and vice versa).
    const float centerDist = length(ssrReconstructCamRel(uv, rawD));
    const float depthTol = max(0.28f, centerDist * 0.075f);
    const int2 maxHalf = int2(max(int(uHalfWidth) - 1, 0), max(int(uHalfHeight) - 1, 0));
    const int2 maxFull = int2(max(int(uFullWidth) - 1, 0), max(int(uFullHeight) - 1, 0));
    const float2 halfPos = uv * float2(max(uHalfWidth, 1u), max(uHalfHeight, 1u)) - 0.5f;
    const int2 h00 = clamp(int2(floor(halfPos)), int2(0, 0), maxHalf);
    const float2 hf = saturate(halfPos - float2(h00));
    float4 bilatSum = float4(0.0f, 0.0f, 0.0f, 0.0f);
    float bilatWSum = 0.0f;
    [unroll]
    for (int hy = 0; hy <= 1; ++hy)
    {
        const float wy = (hy == 0) ? (1.0f - hf.y) : hf.y;
        [unroll]
        for (int hx = 0; hx <= 1; ++hx)
        {
            const float wx = (hx == 0) ? (1.0f - hf.x) : hf.x;
            const int2 hp = clamp(h00 + int2(hx, hy), int2(0, 0), maxHalf);
            const float2 hUv = (float2(hp) + 0.5f) / float2(max(uHalfWidth, 1u), max(uHalfHeight, 1u));
            const int2 hFullPx = clamp(int2(hUv * float2(uFullWidth, uFullHeight)), int2(0, 0), maxFull);
            const float hRawD = gDepth.Load(int3(hFullPx, 0));
            if (isSsrSkyDepth(hRawD))
            {
                continue;
            }
            const float hDist = length(ssrReconstructCamRel(hUv, hRawD));
            const float dErr = abs(hDist - centerDist);
            if (dErr > depthTol)
            {
                continue;
            }
            const float dW = 1.0f - smoothstep(depthTol * 0.35f, depthTol, dErr);
            const float wTap = wx * wy * dW;
            if (wTap > 1e-4f)
            {
                bilatSum += gSsrHalfSrv.Load(int3(hp, 0)) * wTap;
                bilatWSum += wTap;
            }
        }
    }
    if (bilatWSum <= 1e-4f)
    {
        return;
    }
    const float4 ssrSample = bilatSum / bilatWSum;
    // R81 (B6) + R83 (B8): Preserve foreground transparent alpha/water/particles (t2), preserve diffuse/sun
    // illumination on non-metals, and tint metallic reflections (gold/copper) instead of neutralizing them.
    const float alphaOverlay = saturate(gWorldHdrSrv.Load(int3(fullPx, 0)).r);
    const float4 thinG = gThinGBuffer.Load(int3(fullPx, 0));
    const float roughness = saturate(thinG.b);
    const float metallic = saturate(thinG.a);
    const bool isMirrorGlass = (abs(metallic - 0.67f) < 0.12f);
    const float opaqueKeep = saturate(1.0f - alphaOverlay);
    float dxrHybridMask = 1.0f;
    if ((uFlags & 8u) != 0u)
    {
        const float dxrCut = (uDxrRoughCut > 0.01f) ? uDxrRoughCut : 0.35f;
        const float effDxrCut = lerp(min(dxrCut, 0.18f), dxrCut, metallic);
        dxrHybridMask = smoothstep(effDxrCut - 0.015f, effDxrCut + 0.045f, roughness);
    }
    const float w = saturate(ssrSample.a) * opaqueKeep * dxrHybridMask;
    if (w <= 0.01f)
    {
        return;
    }
    const float4 dst = gWorldHdrUav[fullPx];
    const float3 baseHdr = ssrSanitize(dst.rgb);
    const float3 reflHdr = ssrSanitize(ssrSample.rgb);
    const float baseMax = max(baseHdr.r, max(baseHdr.g, baseHdr.b));
    const float3 metalChroma = (baseMax > 1e-3f)
        ? clamp(baseHdr / baseMax, float3(0.25f, 0.25f, 0.25f), float3(1.0f, 1.0f, 1.0f))
        : float3(1.0f, 1.0f, 1.0f);
    const float3 specTint = lerp(float3(1.0f, 1.0f, 1.0f), metalChroma, isMirrorGlass ? 0.0f : metallic);
    const float specReplace = w * (1.0f - 0.35f * smoothstep(0.15f, 0.55f, roughness));
    const float baseRetain = 1.0f - specReplace * lerp(0.50f, 0.85f, metallic);
    const float3 outHdr = baseHdr * baseRetain + reflHdr * specTint * specReplace;
    gWorldHdrUav[fullPx] = float4(outHdr, dst.a);
}
)";
    return kNativeSsrComputeHlsl;
}

const char* firedodoGetNativeContactShadowsComputeHlsl() noexcept
{
    static const char* const kNativeContactShadowsComputeHlsl = R"(
cbuffer ContactShadowsCB : register(b0)
{
    row_major float4x4 uInvViewProj;
    row_major float4x4 uViewProj;
    float3 uSunDirWorld;
    float  uRayMaxDist;
    uint   uWidth;
    uint   uHeight;
    uint   uReverseZ;
    uint   uFrameIndex;
};

Texture2D<float>    gDepth         : register(t0);
Texture2D<float4>   gThinGBuffer   : register(t1);
Texture2D<float>    gAlphaMask     : register(t2);
Texture2D<float4>   gPrimaryAlbedo : register(t3);
RWTexture2D<float4> gWorldHdrUav   : register(u0);

bool isCsSkyDepth(float rawD)
{
    return ((uReverseZ & 1u) != 0u) ? (rawD <= 1e-5f) : (rawD >= 0.9999f);
}

float3 csDecodeOctahedral(float2 enc)
{
    float2 f = enc * 2.0f - 1.0f;
    float3 n = float3(f.x, f.y, 1.0f - abs(f.x) - abs(f.y));
    const float t = saturate(-n.z);
    n.xy += float2(n.x >= 0.0f ? -t : t, n.y >= 0.0f ? -t : t);
    return normalize(n);
}

float3 csReconstructCamRel(float2 uv, float rawD)
{
    const float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    const float4 h = mul(uInvViewProj, float4(ndc, rawD, 1.0f));
    const float invW = (abs(h.w) > 1e-7f) ? (1.0f / h.w) : 1e7f;
    return h.xyz * invW;
}

float csStaticIgn(uint2 px)
{
    const float3 magic = float3(0.06711056f, 0.00583715f, 52.9829189f);
    return frac(magic.z * frac(dot(float2(px), magic.xy)));
}

[numthreads(8, 8, 1)]
void CSContactShadowsMain(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= uWidth || dtid.y >= uHeight)
    {
        return;
    }

    const int2 px = int2(dtid.xy);
    const float rawD = gDepth.Load(int3(px, 0));
    if (isCsSkyDepth(rawD))
    {
        return;
    }
    // Paket 3 + 4.11: Skip rigged avatar geometry (bit 4) and unlit fullbright / emissive surfaces (bit 32)
    // in PrimaryAlbedo.a flags8 so screen-space contact shadows never crush eyes/faces or darken glowing signs.
    if ((uReverseZ & 2u) != 0u)
    {
        const uint albFlags8 = uint(gPrimaryAlbedo.Load(int3(px, 0)).a * 255.0f + 0.5f);
        if ((albFlags8 & (4u | 32u)) != 0u)
        {
            return;
        }
    }

    const float4 gbuf = gThinGBuffer.Load(int3(px, 0));
    float3 N = csDecodeOctahedral(gbuf.xy);
    const float sunLenSq = dot(uSunDirWorld, uSunDirWorld);
    if (sunLenSq <= 1e-6f)
    {
        return;
    }
    const float2 invSize = 1.0f / float2(max(uWidth, 1u), max(uHeight, 1u));
    const float2 uv = (float2(px) + 0.5f) * invSize;
    const float3 posCamRel = csReconstructCamRel(uv, rawD);
    const float camDist = length(posCamRel);
    const float distFade = 1.0f - smoothstep(14.0f, 30.0f, camDist);
    if (distFade <= 0.01f)
    {
        return;
    }
    // R79c: Flip back-facing thin-GBuffer normals face-forward toward camera.
    if (dot(N, -posCamRel) < 0.0f)
    {
        N = -N;
    }
    const float3 sunDir = uSunDirWorld * rsqrt(sunLenSq);
    const float ndotl = dot(N, sunDir);
    if (ndotl <= 0.05f)
    {
        return;
    }

    // 8-neighbor depth+normal coherence guard so alpha-cutout hair & thin foliage edges never speckle
    const int2 maxFull = int2(max(int(uWidth) - 1, 0), max(int(uHeight) - 1, 0));
    const float nearRelThresh = lerp(0.009f, 0.025f, smoothstep(1.5f, 6.0f, camDist));
    uint edgeDiscont = 0u;
    static const int2 kNbrs[8] = {
        int2(1, 0), int2(-1, 0), int2(0, 1), int2(0, -1),
        int2(1, 1), int2(-1, 1), int2(1, -1), int2(-1, -1)
    };
    [unroll]
    for (uint ni = 0u; ni < 8u; ++ni)
    {
        const int2 nPx = clamp(px + kNbrs[ni], int2(0, 0), maxFull);
        const float nD = gDepth.Load(int3(nPx, 0));
        if (isCsSkyDepth(nD))
        {
            ++edgeDiscont;
            continue;
        }
        const float2 nUv = (float2(nPx) + 0.5f) * invSize;
        const float3 nPos = csReconstructCamRel(nUv, nD);
        const float nDist = length(nPos);
        const float relJump = abs(nDist - camDist) / max(camDist, 1.0f);
        float3 nN = csDecodeOctahedral(gThinGBuffer.Load(int3(nPx, 0)).xy);
        if (dot(nN, -nPos) < 0.0f)
        {
            nN = -nN;
        }
        if (relJump > nearRelThresh || (relJump > 0.008f && dot(N, nN) < 0.72f))
        {
            ++edgeDiscont;
        }
    }
    const float thinEdgeFade = saturate(1.0f - float(edgeDiscont) * 0.55f);
    if (thinEdgeFade <= 0.01f)
    {
        return;
    }

    const float rayLen = clamp(camDist * 0.028f, 0.18f, min(max(uRayMaxDist, 0.25f), 0.45f));
    const uint kSteps = 16u;
    const float stepLen = rayLen / float(kSteps);
    const float jitter = csStaticIgn(dtid.xy);
    const float3 rayOrigin = posCamRel + N * max(0.015f, camDist * 0.0025f);
    const float minBias = max(0.012f, camDist * 0.0022f);
    const float thick = max(minBias + 0.075f, camDist * 0.0095f);

    float occ = 0.0f;
    [loop]
    for (uint i = 1u; i <= kSteps; ++i)
    {
        const float t = (float(i) - 0.45f + jitter * 0.25f) * stepLen;
        const float3 p = rayOrigin + sunDir * t;
        const float4 clipP = mul(uViewProj, float4(p, 1.0f));
        if (clipP.w <= 1e-4f)
        {
            break;
        }
        const float2 ndc = clipP.xy / clipP.w;
        const float2 sUv = float2(0.5f + 0.5f * ndc.x, 0.5f - 0.5f * ndc.y);
        if (sUv.x <= 0.001f || sUv.x >= 0.999f || sUv.y <= 0.001f || sUv.y >= 0.999f)
        {
            break;
        }
        const int2 sPx = clamp(int2(sUv * float2(uWidth, uHeight)), int2(0, 0), maxFull);
        const float sRawD = gDepth.Load(int3(sPx, 0));
        if (!isCsSkyDepth(sRawD))
        {
            const float3 scenePos = csReconstructCamRel(sUv, sRawD);
            const float rayDist = length(p);
            const float sceneDist = length(scenePos);
            const float diff = rayDist - sceneDist;
            const float hitEnter = smoothstep(minBias, minBias + 0.022f, diff);
            const float hitExit = 1.0f - smoothstep(minBias + 0.035f, thick, diff);
            const float hitW = hitEnter * hitExit;
            if (hitW > 1e-3f)
            {
                const float wStep = smoothstep(1.0f, 0.0f, float(i) / float(kSteps));
                occ = max(occ, hitW * wStep);
            }
        }
    }

    if (occ > 0.01f)
    {
        const float4 hdr = gWorldHdrUav[px];
        if (!any(isnan(hdr.rgb)) && !any(isinf(hdr.rgb)))
        {
            // R79c + R81 (B6): Do not darken already-shadowed very dark pixels or foreground transparent alpha/particles.
            const float hdrLuma = dot(max(hdr.rgb, 0.0f), float3(0.2126f, 0.7152f, 0.0722f));
            const float litMask = smoothstep(0.03f, 0.14f, hdrLuma);
            const float alphaKeep = saturate(1.0f - saturate(gAlphaMask.Load(int3(px, 0))));
            const float ndotlFade = smoothstep(0.05f, 0.30f, ndotl);
            const float atten = lerp(1.0f, 0.76f, saturate(occ) * distFade * ndotlFade * thinEdgeFade * litMask * alphaKeep);
            gWorldHdrUav[px] = float4(max(hdr.rgb, 0.0f) * atten, hdr.a);
        }
    }
}
)";
    return kNativeContactShadowsComputeHlsl;
}

const char* firedodoGetNativeVolumetricFogComputeHlsl() noexcept
{
    static const char* const kNativeVolumetricFogComputeHlsl = R"(
struct VolFogPunctualLight
{
    float4 posCamRelAndRadius;
    float4 colorLinearAndFalloff;
    float4 spotDirAndCosCutoff;
    float4 projParams;
    row_major float4x4 worldCamRelToProjUvClip;
};

struct VolFogCsmData
{
    row_major float4x4 csmViewProj0;
    row_major float4x4 csmViewProj1;
    row_major float4x4 csmViewProj2;
    row_major float4x4 prevViewProjForCurrCamRel;
    float4 prevCamDeltaAndFroxelDepth;
    float4 eepHazeColorAndDensity;
    float4 csmSplits;             // xyz=cascadeSplits, w=regionWaterHeightZ when uFlags&128
    uint4  projCookieWorldSlots;
    float4 weatherFogParams;      // x=extinction(m^-1), y=baseZ(m), z=scaleHeight(m), w=camWorldZ(m)
    float4 weatherFogOptions;     // x=baseR91DensityScale, y=farMaxDist(m), z=weatherFogActive(0/1), w=enhancedEepHazeBoost
    float4 fogBankCenterAndFade;  // xyz=bankCenterWS, w=fadeDistance(m)
    float4 fogBankExtentsAndExt;  // xyz=halfExtents(m), w=bankExtinction(m^-1)
    float4 fogBankScaleHAndBaseZ; // x=bankScaleHeight(m), y=bankBaseZ(m), z=bankActive(0/1), w=camWorldX(m)
    float4 coastalFrontParams;    // xy=originXY, zw=dirXY
    float4 coastalFrontTiming;    // x=posAlongDir(m), y=halfWidth(m), z=frontActive(0/1), w=camWorldY(m)
    float4 cloudMapParams;        // xy=cloudMapOriginXY, z=invSpan(1/2048), w=cloudShadowStrength[0..1]
    float4 weatherFogLight;       // rgb=light in the weather's fog without the glow around the sun (linear)
    float4 weatherRoofs;          // xyz=place of the map of roofs that the inject pass has in t5 (bit 9), w=1 while roofs keep the weather out
    float4 airLightRow[3];        // clip x, y and w of a camera-relative place, in the view the grid in t2 was filled in (bit 10)
    float4 indoorDustParams;      // x=indoorDustStrength(0..2), y=elapsedTimeSec, z=dustOnlyMode(0/1), w=reserved
};

cbuffer VolFogCB : register(b0)
{
    row_major float4x4 uInvViewProj;
    float4 uSunDirAndVis;
    float4 uFogColorAndDensity;
    uint   uFullWidth;
    uint   uFullHeight;
    uint   uHalfWidth;
    uint   uHalfHeight;
    uint   uLightCount;
    uint   uReverseZ;
    uint   uFrameIndex;
    uint   uFlags; // bit0=hasCsmShadow, bit1=hasHistory, bit3=hasProjectorShadows, bit4=hasForwardAlphaAtten, bit5=hasWeatherHeightFog, bit6=hasWeatherCloudMap, bit7=hasWaterPlaneClamp, bit8=hasPerPixelWaterExclMask, bit9=hasWeatherRoofs, bit10=hasAirLight
    float  uFroxelNearM;
    float  uFroxelFarM;
    float  uNearZ;
    float  uFarZ;
};

Texture2D<float>                     gDepth                : register(t0);
StructuredBuffer<VolFogPunctualLight> gPunctualLights      : register(t1);
Texture3D<float4>                    gVolFogIntegratedSrv  : register(t2);
Texture2DArray<float>                gCsmShadowArray       : register(t3);
StructuredBuffer<VolFogCsmData>      gVolFogCsmData        : register(t4);
Texture2D<float>                     gReactiveMask         : register(t5);
Texture3D<float4>                    gVolFogFroxelSrv      : register(t6);
Texture2DArray<float>                gProjectorShadowArray : register(t7);
Texture2D<float4>                    gProjectorCookie0     : register(t8);
Texture2D<float4>                    gProjectorCookie1     : register(t9);
Texture2D<float4>                    gProjectorCookie2     : register(t10);
Texture2D<float4>                    gProjectorCookie3     : register(t11);
SamplerState                         gLinearClamp          : register(s0);
RWTexture3D<float4>                  gVolFogFroxelUav      : register(u0);
RWTexture2D<float4>                  gWorldHdrUav          : register(u1);

bool isVfSkyDepth(float rawD)
{
    return (uReverseZ != 0u) ? (rawD <= 1e-5f) : (rawD >= 0.9999f);
}

float3 vfReconstructCamRel(float2 uv, float rawD)
{
    const float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    const float4 h = mul(uInvViewProj, float4(ndc, rawD, 1.0f));
    const float invW = (abs(h.w) > 1e-7f) ? (1.0f / h.w) : 1e7f;
    return h.xyz * invW;
}

float vfHash3D(uint3 px, uint frameIdx)
{
    const float3 magic = float3(0.06711056f, 0.00583715f, 52.9829189f);
    const float2 j = float2(px.xy) +
                     float2(float(px.z) * 5.588238f, float(px.z) * 3.173913f) +
                     float2(float(frameIdx % 16u) * 3.17f, float((frameIdx * 5u) % 16u) * 2.41f);
    return frac(magic.z * frac(dot(j, magic.xy)));
}

// Which share of the air here lies under a roof. In the inject pass t5 is the map of roofs (bit 9): how far below the top
// of the map each of them lies. It is 64 m wide and 192 m high, and its last 8 m fade out.
float vfUnderRoof(float3 worldPos, float3 mapPlace)
{
    const float2 at = float2(worldPos.x - mapPlace.x, mapPlace.y - worldPos.y) * 8.0f + 256.0f;
    const float inside = saturate((min(min(at.x, at.y), min(512.0f - at.x, 512.0f - at.y)) - 4.0f) * (1.0f / 64.0f));
    if (inside <= 0.0f)
    {
        return 0.0f;
    }
    const float fromTop = mapPlace.z - worldPos.z;
    float under = 0.0f;
    [unroll]
    for (int i = 0; i < 4; ++i)
    {
        const int2 cell = int2(at) + int2(((i & 1) == 0) ? -2 : 2, (i < 2) ? -2 : 2);
        const float roof = gReactiveMask.Load(int3(cell, 0));
        const float above = fromTop - roof * 192.0f;
        // Where the map is empty there is no roof, also below its lower end, 96 m under the camera. And a platform high
        // up in the air does not keep the fog away.
        under += (roof < 0.999f) ? (0.25f * saturate(above * 8.0f) * (1.0f - smoothstep(15.0f, 40.0f, above))) : 0.0f;
    }
    return under * inside;
}
)"
R"(
// Traced light in the air (CSDxrAirLightMain). In the inject pass t2 is that grid (bit 10), and these numbers are the
// same as in firedodo_d3d12_dxr_air_light_internal.h.
static const float kAirNear = 0.25f;
static const float kAirFar = 96.0f;
static const float kAirCellsZ = 48.0f;
static const float kAirPages = 10.0f;
// The glow around a lamp comes from the damp and the dust of the open air. In a room this much of it is left.
static const float kIndoorGlow = 0.20f;

struct VfAir
{
    float trust;      // 0 where the grid knows nothing
    float open;       // how much of the sky is open above, 0 in a closed room
    float3 bounced;   // light that has bounced, the mean from all directions
    float3 lampShare; // how much of the light of the lamps gets here
};

VfAir vfReadAir(float3 posCamRel, bool wantBounced, bool wantLamps, VolFogCsmData csm)
{
    VfAir air;
    air.trust = 0.0f;
    air.open = 1.0f;
    air.bounced = float3(0.0f, 0.0f, 0.0f);
    air.lampShare = float3(1.0f, 1.0f, 1.0f);
    const float4 pos = float4(posCamRel, 1.0f);
    const float depth = dot(csm.airLightRow[2], pos);
    if ((uFlags & 1024u) == 0u || depth <= 0.05f)
    {
        return air;
    }
    const float2 uv = 0.5f + 0.5f * float2(dot(csm.airLightRow[0], pos), -dot(csm.airLightRow[1], pos)) / depth;
    const float oneCell = 1.0f / kAirCellsZ;
    float place = clamp(
        log2(max(depth, kAirNear) / kAirNear) / log2(kAirFar / kAirNear), 0.5f * oneCell, 1.0f - 0.5f * oneCell);
    float4 known = gVolFogIntegratedSrv.SampleLevel(gLinearClamp, float3(uv, (9.0f + place) / kAirPages), 0.0f);
    if (known.x < 0.08f)
    {
        // Behind a solid surface the grid knows nothing. But on a wall the last slice of the fog in front of it is mixed
        // with the first one behind it, so that one takes what the grid knows one cell closer: the air of the room.
        place = max(place - oneCell, 0.5f * oneCell);
        known = gVolFogIntegratedSrv.SampleLevel(gLinearClamp, float3(uv, (9.0f + place) / kAirPages), 0.0f);
    }
    air.trust = smoothstep(0.01f, 0.06f, known.x) * (1.0f - smoothstep(0.8f * kAirFar, kAirFar, depth));
    if (air.trust <= 0.0f)
    {
        return air;
    }
    air.open = saturate(known.w / known.x);
    [unroll]
    for (uint c = 0u; c < 3u; ++c)
    {
        if (wantBounced)
        {
            air.bounced[c] = max(gVolFogIntegratedSrv.SampleLevel(
                gLinearClamp, float3(uv, (float(c) + place) / kAirPages), 0.0f).x, 0.0f) / known.x;
        }
        if (wantLamps)
        {
            const float through = gVolFogIntegratedSrv.SampleLevel(
                gLinearClamp, float3(uv, (3.0f + float(c) + place) / kAirPages), 0.0f).x;
            const float unblocked = gVolFogIntegratedSrv.SampleLevel(
                gLinearClamp, float3(uv, (6.0f + float(c) + place) / kAirPages), 0.0f).x;
            air.lampShare[c] = (unblocked > 1e-6f) ? saturate(through / unblocked) : 1.0f;
        }
    }
    air.lampShare = lerp(float3(1.0f, 1.0f, 1.0f), air.lampShare, air.trust);
    return air;
}

float vfDustHash3(int3 c)
{
    uint h = uint(c.x) * 374761393u + uint(c.y) * 668265263u + uint(c.z) * 2147483647u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    return float((h ^ (h >> 16u)) & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

float vfDustNoise3(float3 p)
{
    const int3 i = int3(floor(p));
    const float3 f = frac(p);
    const float3 u = f * f * (3.0f - 2.0f * f);
    const float n000 = vfDustHash3(i + int3(0, 0, 0));
    const float n100 = vfDustHash3(i + int3(1, 0, 0));
    const float n010 = vfDustHash3(i + int3(0, 1, 0));
    const float n110 = vfDustHash3(i + int3(1, 1, 0));
    const float n001 = vfDustHash3(i + int3(0, 0, 1));
    const float n101 = vfDustHash3(i + int3(1, 0, 1));
    const float n011 = vfDustHash3(i + int3(0, 1, 1));
    const float n111 = vfDustHash3(i + int3(1, 1, 1));
    const float nx00 = lerp(n000, n100, u.x);
    const float nx10 = lerp(n010, n110, u.x);
    const float nx01 = lerp(n001, n101, u.x);
    const float nx11 = lerp(n011, n111, u.x);
    return lerp(lerp(nx00, nx10, u.y), lerp(nx01, nx11, u.y), u.z);
}

// Slow drifting indoor air currents that give sunbeams and spotlight cones organic floating dust texture.
float vfIndoorDustSwirl(float3 worldPos, float timeSec)
{
    const float3 p0 = worldPos * 0.52f + float3(0.030f, -0.021f, -0.016f) * timeSec;
    const float3 p1 = worldPos * 1.28f + float3(-0.024f, 0.036f, -0.028f) * timeSec;
    return 0.64f * vfDustNoise3(p0) + 0.36f * vfDustNoise3(p1);
}
)"
R"(

float vfSliceToDist(float sliceF, float nearM, float farM, float depthSlices)
{
    const float n = max(nearM, 0.05f);
    const float ratio = max(farM / n, 1.01f);
    return n * pow(ratio, saturate(sliceF / max(depthSlices, 1.0f)));
}

float vfDistToSlice01(float distM, float nearM, float farM)
{
    const float n = max(nearM, 0.05f);
    const float f = max(farM, n * 1.01f);
    return saturate(log(clamp(distM, n, f) / n) / log(f / n));
}

float vfHenyeyGreenstein(float cosTheta, float g)
{
    const float g2 = g * g;
    const float denom = max(1.0f + g2 - 2.0f * g * cosTheta, 0.08f);
    return (1.0f - g2) / (4.0f * 3.14159265f * pow(denom, 1.5f));
}

// R83/R91 (B9): Sample real CSM sun shadow cascades 0..2 at a 3D froxel point so sun shafts
// never illuminate fog inside covered roofs/interiors.
float vfSampleCsmSunVisibility(float3 posCamRel, VolFogCsmData csm)
{
    if ((uFlags & 1u) == 0u)
    {
        return 1.0f;
    }
    uint smW = 0u, smH = 0u, smSlices = 0u;
    gCsmShadowArray.GetDimensions(smW, smH, smSlices);
    if (smW == 0u || smH == 0u || smSlices == 0u)
    {
        return 1.0f;
    }
    [unroll]
    for (uint ci = 0u; ci < 3u; ++ci)
    {
        if (ci >= smSlices)
        {
            break;
        }
        const row_major float4x4 vp = (ci == 0u) ? csm.csmViewProj0 : ((ci == 1u) ? csm.csmViewProj1 : csm.csmViewProj2);
        const float4 lc = mul(vp, float4(posCamRel, 1.0f));
        if (abs(lc.w) > 1e-6f)
        {
            const float3 ndc = lc.xyz / lc.w;
            if (abs(ndc.x) <= 0.96f && abs(ndc.y) <= 0.96f && ndc.z > 0.001f && ndc.z < 0.999f)
            {
                const float2 suv = float2(0.5f + 0.5f * ndc.x, 0.5f - 0.5f * ndc.y);
                const int2 spx = clamp(int2(suv * float2(float(smW), float(smH))), int2(0, 0), int2(int(smW) - 1, int(smH) - 1));
                const float smD = gCsmShadowArray.Load(int4(spx, int(ci), 0));
                const float bias = (ci == 0u) ? 0.0018f : ((ci == 1u) ? 0.0028f : 0.0042f);
                return (ndc.z - bias <= smD) ? 1.0f : 0.0f;
            }
        }
    }
    return 1.0f;
}

// R84 (B9): Sample real 2-slot projector shadow map array in VolFog so club spotlights carve sharp beams.
float vfSampleProjectorShadow(float2 projUv, float projZ, uint projSlice)
{
    if ((uFlags & 8u) == 0u)
    {
        return 1.0f;
    }
    uint pmW = 0u, pmH = 0u, pmSlices = 0u;
    gProjectorShadowArray.GetDimensions(pmW, pmH, pmSlices);
    if (pmW == 0u || pmH == 0u || projSlice >= pmSlices)
    {
        return 1.0f;
    }
    const int2 ppx = clamp(int2(projUv * float2(float(pmW), float(pmH))), int2(0, 0), int2(int(pmW) - 1, int(pmH) - 1));
    const float smD = gProjectorShadowArray.Load(int4(ppx, int(projSlice), 0));
    return (projZ - 0.0028f <= smD) ? 1.0f : 0.0f;
}

float3 vfSrgbToLinearRgb(float3 c)
{
    const float3 s = saturate(c);
    return pow(s, float3(2.2f, 2.2f, 2.2f));
}

// R89 (B9): Sample up to 4 real bound projector gobo/cookie textures for patterned colored fog beams.
bool vfSampleProjectorCookie(uint cookieSlot, float2 projUv, float focusMip, VolFogCsmData csm, out float3 outCookieRgb)
{
    outCookieRgb = float3(1.0f, 1.0f, 1.0f);
    if (cookieSlot <= 2u)
    {
        return false;
    }
    float4 s = float4(1.0f, 1.0f, 1.0f, 1.0f);
    if (cookieSlot == csm.projCookieWorldSlots.x)
    {
        s = gProjectorCookie0.SampleLevel(gLinearClamp, projUv, focusMip);
    }
    else if (cookieSlot == csm.projCookieWorldSlots.y)
    {
        s = gProjectorCookie1.SampleLevel(gLinearClamp, projUv, focusMip);
    }
    else if (cookieSlot == csm.projCookieWorldSlots.z)
    {
        s = gProjectorCookie2.SampleLevel(gLinearClamp, projUv, focusMip);
    }
    else if (cookieSlot == csm.projCookieWorldSlots.w)
    {
        s = gProjectorCookie3.SampleLevel(gLinearClamp, projUv, focusMip);
    }
    else
    {
        return false;
    }
    outCookieRgb = vfSrgbToLinearRgb(s.rgb) * saturate(s.a);
    return true;
}

// Analytical integral of exponential height fog sigma(z) = sigma0 * exp(-max(z - baseZ, 0) / H)
// along ray segment [t0, t1] where z(t) = camWorldZ + rayDirZ * t.
float vfIntegrateHeightFogOpticalDepth(
    float t0,
    float t1,
    float camWorldZ,
    float rayDirZ,
    float sigma0,
    float baseZ,
    float scaleH)
{
    const float segLen = max(t1 - t0, 0.0f);
    if (segLen <= 1e-4f || sigma0 <= 1e-6f)
    {
        return 0.0f;
    }
    const float H = max(scaleH, 0.5f);
    const float z0 = camWorldZ + rayDirZ * t0;
    const float z1 = camWorldZ + rayDirZ * t1;

    // Entire segment at or below baseZ -> constant density sigma0.
    if (z0 <= baseZ && z1 <= baseZ)
    {
        return sigma0 * segLen;
    }

    float dtBelow = 0.0f;
    float zHi0 = z0;
    float zHi1 = z1;
    float dtAbove = segLen;

    // If the segment crosses z = baseZ, split cleanly into below-base and above-base subsegments.
    if ((z0 < baseZ && z1 > baseZ) || (z0 > baseZ && z1 < baseZ))
    {
        const float tCross = clamp((baseZ - camWorldZ) / rayDirZ, t0, t1);
        if (z0 < baseZ)
        {
            dtBelow = max(tCross - t0, 0.0f);
            dtAbove = max(t1 - tCross, 0.0f);
            zHi0 = baseZ;
            zHi1 = z1;
        }
        else
        {
            dtAbove = max(tCross - t0, 0.0f);
            dtBelow = max(t1 - tCross, 0.0f);
            zHi0 = z0;
            zHi1 = baseZ;
        }
    }

    const float a = min(max(zHi0 - baseZ, 0.0f) / H, 20.0f);
    const float b = min(max(zHi1 - baseZ, 0.0f) / H, 20.0f);
    const float diff = b - a;
    float tauAbove = 0.0f;
    if (dtAbove > 1e-4f)
    {
        if (abs(diff) < 1e-3f)
        {
            tauAbove = sigma0 * dtAbove * exp(-0.5f * (a + b));
        }
        else
        {
            tauAbove = sigma0 * dtAbove * ((exp(-a) - exp(-b)) / diff);
        }
    }
    return max(sigma0 * dtBelow + tauAbove, 0.0f);
}

float vfEvalFogBankWeight(float3 worldPos, VolFogCsmData csm)
{
    if (csm.fogBankScaleHAndBaseZ.z <= 0.5f || csm.fogBankExtentsAndExt.w <= 1e-6f)
    {
        return 0.0f;
    }
    const float3 localPos = worldPos - csm.fogBankCenterAndFade.xyz;
    const float3 q = abs(localPos) - max(csm.fogBankExtentsAndExt.xyz, float3(1.0f, 1.0f, 1.0f));
    const float sd = length(max(q, 0.0f)) + min(max(q.x, max(q.y, q.z)), 0.0f);
    return saturate(-sd / max(csm.fogBankCenterAndFade.w, 0.25f));
}

float vfFrontNoise2D(float2 p)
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

float vfEvalCoastalFrontWeight(float2 worldXY, VolFogCsmData csm)
{
    if (csm.coastalFrontTiming.z <= 0.5f)
    {
        return 1.0f;
    }
    const float2 d = worldXY - csm.coastalFrontParams.xy;
    const float proj = dot(d, csm.coastalFrontParams.zw);
    const float warp = (vfFrontNoise2D(worldXY * 0.008f) - 0.5f) * 60.0f +
                       (vfFrontNoise2D(worldXY * 0.022f + float2(13.7f, 7.1f)) - 0.5f) * 24.0f;
    const float distFromCenter = abs(proj - csm.coastalFrontTiming.x + warp);
    const float halfW = max(csm.coastalFrontTiming.y, 12.0f);
    const float edgeSoft = max(halfW * 0.85f, 32.0f);
    return 1.0f - smoothstep(max(halfW - edgeSoft, 0.0f), halfW + edgeSoft, distFromCenter);
}

float vfIntegrateFarFogBankOpticalDepth(
    float t0,
    float t1,
    float3 camWorldPos,
    float3 rayDir,
    VolFogCsmData csm)
{
    if (csm.fogBankScaleHAndBaseZ.z <= 0.5f || csm.fogBankExtentsAndExt.w <= 1e-6f || t1 <= t0 + 0.1f)
    {
        return 0.0f;
    }
    const float3 bMin = csm.fogBankCenterAndFade.xyz - csm.fogBankExtentsAndExt.xyz;
    const float3 bMax = csm.fogBankCenterAndFade.xyz + csm.fogBankExtentsAndExt.xyz;
    const float3 invDir = float3(
        (abs(rayDir.x) > 1e-5f) ? rcp(rayDir.x) : 1e5f,
        (abs(rayDir.y) > 1e-5f) ? rcp(rayDir.y) : 1e5f,
        (abs(rayDir.z) > 1e-5f) ? rcp(rayDir.z) : 1e5f);
    const float3 tA = (bMin - camWorldPos) * invDir;
    const float3 tB = (bMax - camWorldPos) * invDir;
    const float3 tMinV = min(tA, tB);
    const float3 tMaxV = max(tA, tB);
    const float tEnter = max(t0, max(tMinV.x, max(tMinV.y, tMinV.z)));
    const float tExit  = min(t1, min(tMaxV.x, min(tMaxV.y, tMaxV.z)));
    if (tExit <= tEnter + 0.1f)
    {
        return 0.0f;
    }
    const float tMid = 0.5f * (tEnter + tExit);
    const float3 midPos = camWorldPos + rayDir * tMid;
    const float edgeSoft = saturate((tExit - tEnter) / max(csm.fogBankCenterAndFade.w, 1.0f));
    const float midW = max(vfEvalFogBankWeight(midPos, csm), edgeSoft * 0.65f);
    const float tau = vfIntegrateHeightFogOpticalDepth(
        tEnter, tExit, camWorldPos.z, rayDir.z,
        csm.fogBankExtentsAndExt.w * midW,
        csm.fogBankScaleHAndBaseZ.y,
        csm.fogBankScaleHAndBaseZ.x);
    return tau;
}
)"
R"(
// R91 (B9 / Graphics 4.10): Pass 1 - 3D Froxel Scattering & Extinction Injection + 3D Temporal Reprojection.
[numthreads(8, 8, 4)]
void CSVolumetricFogHalfRes(uint3 dtid : SV_DispatchThreadID)
{
    const VolFogCsmData csmData = gVolFogCsmData[0];
    const uint froxelD = max(uint(csmData.prevCamDeltaAndFroxelDepth.w + 0.5f), 1u);
    if (dtid.x >= uHalfWidth || dtid.y >= uHalfHeight || dtid.z >= froxelD)
    {
        return;
    }

    const float2 uv = (float2(dtid.xy) + 0.5f) / float2(max(uHalfWidth, 1u), max(uHalfHeight, 1u));
    const float farD = (uReverseZ != 0u) ? 0.004f : 0.996f;
    const float3 farPos = vfReconstructCamRel(uv, farD);
    const float farLenSq = dot(farPos, farPos);
    if (farLenSq <= 1e-6f)
    {
        gVolFogFroxelUav[dtid] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }
    const float3 rayDir = farPos * rsqrt(farLenSq);
    const float froxelNear = max(uFroxelNearM, 0.1f);
    const float froxelFar = max(uFroxelFarM, froxelNear + 1.0f);
    const float d0 = vfSliceToDist(float(dtid.z), froxelNear, froxelFar, float(froxelD));
    const float d1 = vfSliceToDist(float(dtid.z + 1u), froxelNear, froxelFar, float(froxelD));
    const float dCenter = 0.5f * (d0 + d1);
    const float jitter = vfHash3D(dtid, uFrameIndex);
    const float dSample = lerp(d0, d1, 0.15f + 0.70f * jitter);
    const float3 p = rayDir * dSample;

    const bool hasWeatherFog = ((uFlags & 32u) != 0u) && (csmData.weatherFogOptions.z > 0.5f);
    const float3 worldPos = p + float3(
        csmData.fogBankScaleHAndBaseZ.w, csmData.coastalFrontTiming.w, csmData.weatherFogParams.w);
    // Whether this air is under open sky or in a room. The grid of traced light tells, and the map of roofs where the grid
    // knows nothing. There the map is asked a little closer to the camera, for the reason that stands in vfReadAir.
    const VfAir air = vfReadAir(p, csmData.fogBankScaleHAndBaseZ.z > 0.5f, uLightCount > 0u, csmData);
    const float roofs = ((uFlags & 512u) != 0u)
        ? vfUnderRoof(worldPos - rayDir * (1.5f * (1.0f - air.trust) * (d1 - d0)), csmData.weatherRoofs.xyz)
        : 0.0f;
    const float open = lerp(1.0f - roofs, air.open, air.trust);
    const float enhHazeBoost = max(csmData.weatherFogOptions.w, 0.0f);
    const float baseR91Scale = (hasWeatherFog || enhHazeBoost > 1e-3f)
        ? max(csmData.weatherFogOptions.x, 0.0f)
        : max(uFogColorAndDensity.w, 0.0f);
    // Keep vertical height falloff non-negative in camera-relative Z so tilting the camera downward
    // never thickens foreground fog, while preserving natural altitude fade looking up into the sky.
    const float heightFactor = exp(-clamp(max(p.z, 0.0f) * 0.035f + 0.15f, 0.0f, 3.5f));
    const float eepHazeDensInit = saturate(csmData.eepHazeColorAndDensity.w);
    // Keep Enhanced EEP atmospheric perspective strictly in the distance (>22 m) so foreground
    // avatars, indoor rooms, and close-up RT/PT contrast never get veiled by milky near-field haze.
    const float enhDistFade = smoothstep(22.0f, 95.0f, dSample);
    const float enhSigma = (enhHazeBoost > 1e-3f)
        ? (enhHazeBoost * eepHazeDensInit * (0.0011f + 0.0012f * heightFactor) * enhDistFade * open)
        : 0.0f;
    // Separate R91 volumetric fog into three physical roles so outdoor sunlight scattering looks
    // natural and crisp even without RT/PT while preserving near-field club spotlight cones:
    //  1) Sunbeam scattering starts past immediate foreground (5..22 m) and is CSM shadow-gated.
    //  2) Global ambient aerial haze starts in the mid/far field (18..85 m) and stays thin/shadow-gated.
    //  3) Punctual spotlights/projectors keep clean near-field dust density without darkening scenes.
    const float r91SunDistFade = smoothstep(5.0f, 22.0f, dSample);
    const float r91AmbDistFade = smoothstep(18.0f, 85.0f, dSample);
    const float denseT = saturate((baseR91Scale - 0.75f) / 1.75f);
    const float outdoorScale = baseR91Scale * (1.0f + 0.55f * max(baseR91Scale - 0.75f, 0.0f));
    const float effAmbDistFade = lerp(r91AmbDistFade, smoothstep(5.0f, 32.0f, dSample), denseT);
    const float dustStr = max(csmData.indoorDustParams.x, 0.0f);
    const float indoorMask = saturate(1.0f - open);
    const float indoorDustW = saturate(dustStr) * indoorMask;
    const float dustSwirl = (dustStr > 1e-3f && indoorMask > 0.02f)
        ? vfIndoorDustSwirl(worldPos, csmData.indoorDustParams.y)
        : 0.5f;
    const float dustBeamMod = lerp(1.0f, lerp(0.55f, 1.55f, dustSwirl), indoorDustW);
    const bool hasCsmShadowsInit = ((uFlags & 1u) != 0u);
    const float indoorSunDistFade = hasCsmShadowsInit
        ? lerp(r91SunDistFade, max(r91SunDistFade, smoothstep(0.60f, 3.8f, dSample)), indoorDustW)
        : r91SunDistFade;
    const float sunDustScale = max(
        baseR91Scale * (1.0f + 0.25f * max(baseR91Scale - 0.75f, 0.0f)),
        hasCsmShadowsInit ? (dustStr * 0.85f * indoorMask) : 0.0f);
    const float r91SunSigma = sunDustScale * (0.0015f + 0.0021f * heightFactor) * indoorSunDistFade *
        (1.0f + 0.55f * dustStr * indoorMask) * dustBeamMod;
    const float r91AmbSigma = outdoorScale * (0.0014f + 0.0020f * heightFactor) * effAmbDistFade * open;
    const float r91SpotSigma = baseR91Scale * (0.0032f + 0.0028f * heightFactor);
    const float r91ConeSigma = max(baseR91Scale, dustStr * 0.75f * indoorMask) *
        (0.0032f + 0.0028f * heightFactor) * (1.0f + 0.35f * dustStr * indoorMask) * dustBeamMod;
    const float r91ExtSigma = r91AmbSigma + enhSigma;
    float globalWeatherSigma = 0.0f;
    float bankSigma = 0.0f;
    if (hasWeatherFog)
    {
        const float frontW = vfEvalCoastalFrontWeight(worldPos.xy, csmData);
        const float hAbove = max(worldPos.z - csmData.weatherFogParams.y, 0.0f);
        const float scaleH = max(csmData.weatherFogParams.z, 0.5f);
        // The fog of the weather stays outdoors. The map knows roofs of glass, which the rays of the grid go through. The
        // grid knows rooms further away than the map reaches, and leaves nothing in them. A fog bank that somebody has
        // placed may well be in a room.
        globalWeatherSigma = max(csmData.weatherFogParams.x, 0.0f) * exp(-min(hAbove / scaleH, 20.0f)) * frontW *
            min(1.0f - roofs, lerp(1.0f, air.open, air.trust * csmData.weatherRoofs.w));

        const float bankW = vfEvalFogBankWeight(worldPos, csmData);
        if (bankW > 1e-4f)
        {
            const float bankHAbove = max(worldPos.z - csmData.fogBankScaleHAndBaseZ.y, 0.0f);
            const float bankScaleH = max(csmData.fogBankScaleHAndBaseZ.x, 0.5f);
            bankSigma = csmData.fogBankExtentsAndExt.w * bankW * exp(-min(bankHAbove / bankScaleH, 20.0f));
        }
    }
    const float localSigma = r91ExtSigma + globalWeatherSigma + bankSigma;

    const float sunLenSq = dot(uSunDirAndVis.xyz, uSunDirAndVis.xyz);
    const float3 sunDir = (sunLenSq > 1e-6f) ? (uSunDirAndVis.xyz * rsqrt(sunLenSq)) : float3(0.0f, 0.0f, 1.0f);
    const float sunPhase = vfHenyeyGreenstein(dot(rayDir, sunDir), 0.65f);

    const float3 eepHazeRgb = max(csmData.eepHazeColorAndDensity.rgb, float3(0.01f, 0.01f, 0.01f));
    const float eepHazeDens = saturate(csmData.eepHazeColorAndDensity.w);
    const float3 sunScatterCol = max(uFogColorAndDensity.rgb, float3(0.0f, 0.0f, 0.0f));
    // Convert sRGB-encoded EEP horizon haze and direct sun colors to linear HDR so volumetric
    // scattering matches scene color saturation and never lifts dark/night scenes into milky grey.
    const float3 eepHazeLin = pow(min(eepHazeRgb * 0.5f, float3(2.0f, 2.0f, 2.0f)), float3(2.2f, 2.2f, 2.2f));
    const float3 sunScatterLin = vfSrgbToLinearRgb(sunScatterCol);

    const bool hasCsmShadows = ((uFlags & 1u) != 0u);
    float sunShadowVis = vfSampleCsmSunVisibility(p, csmData);
    // Weather Phase 4 (Section 5D): Project world-space 2D Cloud Coverage Map along sunDir
    // into the froxel injection pass so volumetric god-rays/sunbeams move with clouds!
    if (((uFlags & 64u) != 0u) && (csmData.cloudMapParams.z > 1e-6f) && (csmData.cloudMapParams.w > 1e-3f))
    {
        const float3 camWorldForCloud = float3(
            csmData.fogBankScaleHAndBaseZ.w,
            csmData.coastalFrontTiming.w,
            csmData.weatherFogParams.w);
        const float3 worldP = p + camWorldForCloud;
        const float cloudAlt = max(240.0f, camWorldForCloud.z + 120.0f);
        const float denom = max(0.14f, abs(sunDir.z));
        const float2 projXY = worldP.xy + (sunDir.xy / denom) * max(0.0f, cloudAlt - worldP.z);
        const float2 cmUv = frac((projXY - csmData.cloudMapParams.xy) * csmData.cloudMapParams.z + 0.5f);
        const float cloudCov = saturate(gDepth.SampleLevel(gLinearClamp, cmUv, 0.0f));
        sunShadowVis *= (1.0f - cloudCov * saturate(csmData.cloudMapParams.w) * 0.78f);
    }
    const float enhAmbShadowGate = !hasWeatherFog
        ? (hasCsmShadows ? (0.40f + 0.60f * sunShadowVis) : 0.70f)
        : 1.0f;
    const float r91AmbShadowGate = hasCsmShadows ? (0.35f + 0.65f * sunShadowVis) : 0.55f;
    // Taper direct sunbeams beyond the active CSM cascade range so distant unshadowed interiors
    // never glow falsely, and keep sun scattering subtle/far-only when CSM shadows are OFF.
    const float csmFarM = max(csmData.csmSplits.z, 48.0f);
    const float r91SunCsmGate = hasCsmShadows
        ? lerp(1.0f, 0.30f, smoothstep(csmFarM * 0.80f, csmFarM * 1.25f, dSample))
        : (0.22f * smoothstep(24.0f, 90.0f, dSample));
    const float sunVisTerm = saturate(uSunDirAndVis.w) * sunShadowVis;
    const float3 r91AmbLight =
        eepHazeLin * (0.42f * (1.0f - 0.20f * eepHazeDens) * r91AmbShadowGate) +
        csmData.weatherFogLight.rgb * (0.20f * r91AmbShadowGate * (0.35f + 0.65f * denseT));
    const float3 r91SunLight = sunScatterLin * (0.72f * sunVisTerm * (0.04f + sunPhase) * r91SunCsmGate);
    const float3 enhBaseLight = eepHazeLin * (0.13f * (1.0f - 0.35f * eepHazeDens) * enhAmbShadowGate) +
                                sunScatterLin * (0.55f * sunVisTerm * sunPhase * r91SunCsmGate);
    const float3 weatherBaseLight = csmData.weatherFogLight.rgb +
                                    sunScatterLin * (0.35f * sunVisTerm * sunPhase);
    float3 coneLight = float3(0.0f, 0.0f, 0.0f); // beams, which show in the air of a club as well
    float3 glowLight = float3(0.0f, 0.0f, 0.0f); // the glow around lamps that shine in every direction
)"
R"(
    const uint maxLights = min(uLightCount, 64u);
    [loop]
    for (uint li = 0u; li < maxLights; ++li)
    {
        const float4 posRad = gPunctualLights[li].posCamRelAndRadius;
        const float radius = posRad.w;
        if (radius <= 0.15f || !isfinite(radius))
        {
            continue;
        }
        const float4 spotCut = gPunctualLights[li].spotDirAndCosCutoff;
        const float spotDirLenSq = dot(spotCut.xyz, spotCut.xyz);
        const bool isSpot = (spotCut.w > -0.99f && spotDirLenSq > 1e-6f);
        const float3 spotDir = isSpot ? (spotCut.xyz * rsqrt(spotDirLenSq)) : float3(0.0f, 0.0f, -1.0f);
        const float3 effLightPos = isSpot ? (posRad.xyz + spotDir * 0.08f) : posRad.xyz;
        const float3 toSample = p - effLightPos;
        const float dSq = dot(toSample, toSample);
        const float rSq = radius * radius;
        if (dSq >= rSq || dSq <= 1e-5f)
        {
            continue;
        }
        const float dist = sqrt(dSq);
        const float normD2 = dSq / rSq;
        const float win = 1.0f - normD2;
        const float4 colFall = gPunctualLights[li].colorLinearAndFalloff;
        const float dAtten = (win * win) * rcp(1.0f + clamp(colFall.w, 0.0f, 4.0f) * normD2 * 2.5f);

        const float3 L_to_p = toSample / dist;
        float coneAtten = 0.28f;
        float projShadowVis = 1.0f;
        float3 projCookieRgb = float3(1.0f, 1.0f, 1.0f);
        const float4 projParams = gPunctualLights[li].projParams;
        const uint projCode = uint(max(projParams.w, 0.0f) + 0.5f);
        const bool isProjector = ((projCode & 1u) != 0u);
        const uint projShadowSlicePlus1 = (projCode >> 1u) & 3u;
        if (isProjector)
        {
            const float4 projClip = mul(gPunctualLights[li].worldCamRelToProjUvClip, float4(p, 1.0f));
            if (projClip.w <= 1e-5f)
            {
                continue;
            }
            const float invPw = rcp(projClip.w);
            const float2 projUv = projClip.xy * invPw;
            const float projZ = projClip.z * invPw;
            if (projUv.x <= 0.0f || projUv.x >= 1.0f || projUv.y <= 0.0f || projUv.y >= 1.0f || projZ <= 0.001f || projZ >= 0.999f)
            {
                continue;
            }
            const float2 border2 = min(projUv, 1.0f - projUv);
            const float frustumSoft = smoothstep(0.0f, 0.055f, min(border2.x, border2.y));
            const uint cookieSlot = uint(max(projParams.x, 0.0f) + 0.5f);
            const float focusMip = max(1.0f, saturate((dist - projParams.z) / max(radius, 0.1f)) * 5.0f);
            if (vfSampleProjectorCookie(cookieSlot, projUv, focusMip, csmData, projCookieRgb))
            {
                if (max(projCookieRgb.r, max(projCookieRgb.g, projCookieRgb.b)) <= 1e-3f)
                {
                    continue;
                }
                coneAtten = 1.65f * frustumSoft;
            }
            else
            {
                const float2 centered = (projUv - 0.5f) * 2.0f;
                const float cookieBeam = saturate(1.0f - dot(centered, centered) * 0.45f);
                coneAtten = 1.55f * frustumSoft * cookieBeam;
            }
            if (projShadowSlicePlus1 > 0u)
            {
                projShadowVis = vfSampleProjectorShadow(projUv, projZ, projShadowSlicePlus1 - 1u);
                if (projShadowVis <= 0.01f)
                {
                    continue;
                }
            }
        }
        else if (isSpot)
        {
            const float cTheta = dot(L_to_p, spotDir);
            if (cTheta <= spotCut.w)
            {
                continue;
            }
            const float coneEdge = smoothstep(spotCut.w, min(1.0f, spotCut.w + max(0.02f, (1.0f - spotCut.w) * 0.30f)), cTheta);
            coneAtten = 1.38f * coneEdge;
        }

        const float phase = vfHenyeyGreenstein(dot(-rayDir, L_to_p), 0.48f);
        // Walls stop a lamp in the air as on a surface. A lamp with a shadow map of its own is not in the grid.
        const float3 lampLight = max(colFall.rgb, 0.0f) * projCookieRgb *
            (((projCode & 6u) != 0u) ? float3(1.0f, 1.0f, 1.0f) : air.lampShare) *
            (dAtten * coneAtten * projShadowVis * (0.35f + phase) * 0.85f);
        if (isProjector || isSpot)
        {
            coneLight += lampLight;
        }
        else
        {
            glowLight += lampLight;
        }
    }
    const float3 glowIndoorLight = glowLight * lerp(kIndoorGlow, 1.0f, open);
    const float3 punctualLight = coneLight + glowIndoorLight;
    // A fog bank in a room is lit by the room and not by the sky, and the lamps glow in full there.
    const float3 bankLight = lerp(weatherBaseLight, air.bounced, air.trust * (1.0f - air.open)) + coneLight + glowLight;

    const float3 totalScatterPerM =
        min(r91AmbLight, float3(4.5f, 4.5f, 4.5f)) * r91AmbSigma +
        min(r91SunLight, float3(4.5f, 4.5f, 4.5f)) * r91SunSigma +
        min(enhBaseLight, float3(4.5f, 4.5f, 4.5f)) * enhSigma +
        min(coneLight, float3(4.5f, 4.5f, 4.5f)) * max(r91ConeSigma, enhSigma) +
        min(glowIndoorLight, float3(4.5f, 4.5f, 4.5f)) * max(r91SpotSigma, enhSigma) +
        min(weatherBaseLight + punctualLight, float3(4.5f, 4.5f, 4.5f)) * globalWeatherSigma +
        min(bankLight, float3(4.5f, 4.5f, 4.5f)) * bankSigma;
    float4 curCell = float4(totalScatterPerM, localSigma);

    // True 3D froxel temporal reprojection using unjittered froxel center + prevViewProjForCurrCamRel.
    if ((uFlags & 2u) != 0u)
    {
        const float3 pUnjittered = rayDir * dCenter;
        const float4 prevClip = mul(csmData.prevViewProjForCurrCamRel, float4(pUnjittered, 1.0f));
        if (prevClip.w > 1e-5f)
        {
            const float invPw = rcp(prevClip.w);
            const float2 prevUv = float2(0.5f + 0.5f * prevClip.x * invPw, 0.5f - 0.5f * prevClip.y * invPw);
            const float3 pPrevCamRel = pUnjittered + csmData.prevCamDeltaAndFroxelDepth.xyz;
            const float prevDist = length(pPrevCamRel);
            if (!any(isnan(prevUv)) && !any(isinf(prevUv)) &&
                prevUv.x >= 0.002f && prevUv.x <= 0.998f &&
                prevUv.y >= 0.002f && prevUv.y <= 0.998f &&
                prevDist >= froxelNear && prevDist <= froxelFar)
            {
                const float prevW = vfDistToSlice01(prevDist, froxelNear, froxelFar);
                const float4 prevCell = gVolFogFroxelSrv.SampleLevel(gLinearClamp, float3(prevUv, prevW), 0.0f);
                if (all(isfinite(prevCell)))
                {
                    const float uvShift = length(prevUv - uv);
                    const float alpha = lerp(0.10f, 0.36f, saturate(uvShift * 18.0f));
                    curCell = lerp(prevCell, curCell, alpha);
                }
            }
        }
    }

    gVolFogFroxelUav[dtid] = curCell;
}
)"
R"(
// R91 (B9 / Graphics 4.10): Pass 2 - Analytical front-to-back 64-slice froxel transmittance integration.
[numthreads(8, 8, 1)]
void CSVolumetricFogAccumulate(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= uHalfWidth || dtid.y >= uHalfHeight)
    {
        return;
    }
    const VolFogCsmData csmData = gVolFogCsmData[0];
    const uint froxelD = clamp(uint(csmData.prevCamDeltaAndFroxelDepth.w + 0.5f), 1u, 128u);
    const float froxelNear = max(uFroxelNearM, 0.1f);
    const float froxelFar = max(uFroxelFarM, froxelNear + 1.0f);
    const bool hasWeatherFog = ((uFlags & 32u) != 0u) && (csmData.weatherFogOptions.z > 0.5f);
    const float enhHazeBoost = max(csmData.weatherFogOptions.w, 0.0f);
    const float densityScale = (hasWeatherFog || enhHazeBoost > 1e-3f)
        ? max(csmData.weatherFogOptions.x, 0.0f)
        : max(uFogColorAndDensity.w, 0.0f);
    const float eepHazeDens = saturate(csmData.eepHazeColorAndDensity.w);
    const float denseTAccum = saturate((densityScale - 0.75f) / 1.5f);
    const float extraExtScale = hasWeatherFog
        ? 1.0f
        : saturate(max(densityScale * 0.42f, enhHazeBoost * 0.22f) * lerp(1.0f - 0.45f * eepHazeDens, 1.0f, denseTAccum));

    float3 accumScatter = float3(0.0f, 0.0f, 0.0f);
    float transmittance = 1.0f;
    float prevD = froxelNear;

    [loop]
    for (uint z = 0u; z < froxelD; ++z)
    {
        const float nextD = vfSliceToDist(float(z + 1u), froxelNear, froxelFar, float(froxelD));
        const float dt = max(nextD - prevD, 0.01f);
        // Whoever reads the volume takes this for the fog up to the middle of the slice. The fog of the weather goes on
        // beyond the volume, so there it has to be just that: with the fog up to the far edge there was too much of it
        // near the end, and the last six metres went missing at 128 m. From above that was a ring around the camera.
        const float upTo = hasWeatherFog
            ? max(vfSliceToDist(float(z) + 0.5f, froxelNear, froxelFar, float(froxelD)) - prevD, 0.005f)
            : dt;
        prevD = nextD;

        const float4 cell = gVolFogFroxelSrv.Load(int4(int(dtid.x), int(dtid.y), int(z), 0));
        const float3 scatterPerM = max(cell.rgb, 0.0f);
        const float sigma = max(cell.a, 0.0f);
        const float sliceTrans = exp(-sigma * dt);
        const float3 sliceInteg = (sigma > 1e-4f)
            ? (scatterPerM * (1.0f - sliceTrans) / sigma)
            : (scatterPerM * dt);

        const float upToTrans = exp(-sigma * upTo);
        const float3 upToInteg = (sigma > 1e-4f)
            ? (scatterPerM * (1.0f - upToTrans) / sigma)
            : (scatterPerM * upTo);
        const float outTrans = lerp(1.0f, transmittance * upToTrans, extraExtScale);
        gVolFogFroxelUav[uint3(dtid.xy, z)] = float4(
            min(accumScatter + transmittance * upToInteg, float3(3.5f, 3.5f, 3.5f)),
            saturate(outTrans));

        accumScatter += transmittance * sliceInteg;
        transmittance *= sliceTrans;
    }
}

// R91 (B9 / Graphics 4.10): Pass 3 - Full-res depth-matched trilinear 3D froxel composite
// with reactive alpha/water attenuation to prevent double-fogging transparents.
[numthreads(8, 8, 1)]
void CSVolumetricFogComposite(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= uFullWidth || dtid.y >= uFullHeight)
    {
        return;
    }
    const int2 fullPx = int2(dtid.xy);
    const float2 uv = (float2(fullPx) + 0.5f) / float2(max(uFullWidth, 1u), max(uFullHeight, 1u));
    const float rawD = gDepth.Load(int3(fullPx, 0));
    const bool isSky = isVfSkyDepth(rawD);

    const VolFogCsmData csmData = gVolFogCsmData[0];
    const bool hasWeatherFog = ((uFlags & 32u) != 0u) && (csmData.weatherFogOptions.z > 0.5f);
    const bool hasWaterPlane = ((uFlags & 128u) != 0u);
    const float froxelNear = max(uFroxelNearM, 0.1f);
    const float froxelFar = max(uFroxelFarM, froxelNear + 1.0f);
    float endDist = froxelFar;
    float3 rayDir = float3(0.0f, 1.0f, 0.0f);
    bool rayDirValid = false;
    if (!isSky)
    {
        const float3 endPos = vfReconstructCamRel(uv, rawD);
        endDist = length(endPos);
        if (endDist > 1e-4f)
        {
            rayDir = endPos / endDist;
            rayDirValid = true;
        }
    }
    else
    {
        const float farD = (uReverseZ != 0u) ? 0.004f : 0.996f;
        const float3 farPos = vfReconstructCamRel(uv, farD);
        const float farLenSq = dot(farPos, farPos);
        if (farLenSq > 1e-6f)
        {
            rayDir = farPos * rsqrt(farLenSq);
            rayDirValid = true;
        }
        if (hasWeatherFog)
        {
            endDist = max(csmData.weatherFogOptions.y, froxelFar + 1.0f);
        }
    }
    // Clamp air-fog distance to the region water surface for above-water downward rays so ocean water
    // and submerged shorelines share exact unified 0..512m froxel + height fog with opaque & PBR alpha.
    // When bit 8 is set, gProjectorCookie0 holds the full-res per-pixel WaterExclusion mask so dry boat
    // hulls / underwater rooms skip the water clamp locally without toggling fog across the entire ocean.
    const bool pxWaterExcluded = ((uFlags & 256u) != 0u) && (gProjectorCookie0.Load(int3(fullPx, 0)).r > 0.5f);
    bool hitWaterPlane = false;
    if (hasWaterPlane && !pxWaterExcluded && rayDirValid && rayDir.z < -1e-4f)
    {
        const float camWorldZ = csmData.weatherFogParams.w;
        const float waterZ = csmData.csmSplits.w;
        if (camWorldZ > waterZ + 0.01f)
        {
            const float waterPlaneDist = (waterZ - camWorldZ) / rayDir.z;
            if (waterPlaneDist >= 0.0f && waterPlaneDist < endDist)
            {
                endDist = waterPlaneDist;
                hitWaterPlane = true;
            }
        }
    }
    const bool isSkyRay = isSky && !hitWaterPlane;
    if (endDist <= froxelNear * 0.5f)
    {
        return;
    }

    const float w = vfDistToSlice01(endDist, froxelNear, froxelFar);
    const float4 fogSample = gVolFogIntegratedSrv.SampleLevel(gLinearClamp, float3(uv, w), 0.0f);
    if (any(isnan(fogSample)) || any(isinf(fogSample)))
    {
        return;
    }
    const float4 dst = gWorldHdrUav[fullPx];
    if (any(isnan(dst.rgb)) || any(isinf(dst.rgb)))
    {
        return;
    }

    float opaqueBlend = 1.0f;
    if ((uFlags & 16u) != 0u)
    {
        const float reactW = saturate(gReactiveMask.Load(int3(fullPx, 0)));
        opaqueBlend = 1.0f - saturate(reactW * 1.15f);
    }
    if (opaqueBlend <= 1e-3f)
    {
        return;
    }

    float3 totalScatter = max(fogSample.rgb, 0.0f);
    const float baseDensityComp = (hasWeatherFog || csmData.weatherFogOptions.w > 1e-3f)
        ? max(csmData.weatherFogOptions.x, 0.0f)
        : max(uFogColorAndDensity.w, 0.0f);
    const float minTransNonWeather = lerp(0.25f, 0.06f, saturate((baseDensityComp - 0.75f) / 1.75f));
    float totalTrans = clamp(fogSample.a, hasWeatherFog ? 0.02f : minTransNonWeather, 1.0f);
    if (isSkyRay && !hasWeatherFog)
    {
        // Smoothly release baseline volumetric fog transmittance and temper scatter above the
        // horizon so the EEP sky dome stays clear without a hard discontinuity at distant silhouettes.
        const float skyElevBlend = rayDirValid ? smoothstep(0.0f, 0.18f, max(rayDir.z, 0.0f)) : 1.0f;
        totalTrans = lerp(totalTrans, 1.0f, skyElevBlend);
        totalScatter *= lerp(1.0f, 0.40f, skyElevBlend);
    }

    // Seamless analytical height-fog + distant OBB fog-bank continuation beyond the 128 m froxel range. The volume knows
    // the fog up to the middle of its last slice (CSVolumetricFogAccumulate).
    const float froxelD = float(clamp(uint(csmData.prevCamDeltaAndFroxelDepth.w + 0.5f), 1u, 128u));
    const float knownTo = vfSliceToDist(froxelD - 0.5f, froxelNear, froxelFar, froxelD);
    if (hasWeatherFog && rayDirValid && endDist > knownTo)
    {
        const float farMaxDist = max(csmData.weatherFogOptions.y, froxelFar + 1.0f);
        const float farEnd = isSkyRay ? farMaxDist : min(endDist, farMaxDist);
        const float3 camWorldPos = float3(
            csmData.fogBankScaleHAndBaseZ.w,
            csmData.coastalFrontTiming.w,
            csmData.weatherFogParams.w);
        float farFrontW = 1.0f;
        if (csmData.coastalFrontTiming.z > 0.5f)
        {
            const float f0 = vfEvalCoastalFrontWeight(camWorldPos.xy + rayDir.xy * lerp(knownTo, farEnd, 0.15f), csmData);
            const float f1 = vfEvalCoastalFrontWeight(camWorldPos.xy + rayDir.xy * lerp(knownTo, farEnd, 0.40f), csmData);
            const float f2 = vfEvalCoastalFrontWeight(camWorldPos.xy + rayDir.xy * lerp(knownTo, farEnd, 0.65f), csmData);
            const float f3 = vfEvalCoastalFrontWeight(camWorldPos.xy + rayDir.xy * lerp(knownTo, farEnd, 0.90f), csmData);
            const float elevFade = isSkyRay ? (1.0f - smoothstep(0.05f, 0.35f, rayDir.z)) : 1.0f;
            farFrontW = 0.25f * (f0 + f1 + f2 + f3) * elevFade;
        }
        const float tauGlobalFar = vfIntegrateHeightFogOpticalDepth(
            knownTo,
            farEnd,
            camWorldPos.z,
            rayDir.z,
            max(csmData.weatherFogParams.x, 0.0f) * farFrontW,
            csmData.weatherFogParams.y,
            csmData.weatherFogParams.z);
        const float tauBankFar = vfIntegrateFarFogBankOpticalDepth(
            knownTo,
            farEnd,
            camWorldPos,
            rayDir,
            csmData);
        const float tauFar = tauGlobalFar + tauBankFar;
        if (tauFar > 1e-5f)
        {
            const float farTrans = exp(-min(tauFar, 8.0f));
            const float3 sunScatterCol = max(uFogColorAndDensity.rgb, float3(0.0f, 0.0f, 0.0f));
            const float sunLenSq = dot(uSunDirAndVis.xyz, uSunDirAndVis.xyz);
            const float3 sunDir = (sunLenSq > 1e-6f) ? (uSunDirAndVis.xyz * rsqrt(sunLenSq)) : float3(0.0f, 0.0f, 1.0f);
            const float sunPhase = vfHenyeyGreenstein(dot(rayDir, sunDir), 0.65f);
            const float3 weatherFarLight = csmData.weatherFogLight.rgb +
                                           vfSrgbToLinearRgb(sunScatterCol) * (0.35f * saturate(uSunDirAndVis.w) * sunPhase);
            const float3 farScatter = min(weatherFarLight, float3(16.0f, 16.0f, 16.0f)) * (1.0f - farTrans);
            totalScatter = totalScatter + totalTrans * farScatter;
            totalTrans = clamp(totalTrans * farTrans, 0.02f, 1.0f);
        }
    }

    const float3 inScatter = totalScatter * opaqueBlend;
    const float trans = lerp(1.0f, totalTrans, opaqueBlend);
    gWorldHdrUav[fullPx] = float4(max(dst.rgb, 0.0f) * trans + inScatter, dst.a);
}
)";
    return kNativeVolumetricFogComputeHlsl;
}

const char* firedodoGetScreenSpaceSunShadowComputeHlsl() noexcept
{
    // R85 (DXR 6.2 + Screen-Space 16-tap PCSS): Unified per-pixel sun shadow visibility mask
    // evaluated once after Z-prepass + CSM (eliminating overdraw in forward lit passes) and
    // optionally fused with velocity-reprojected DXR ray-traced sun shadows within 0..48 m.
    static const char* const kScreenSpaceSunShadowComputeHlsl = R"(
cbuffer ScreenShadowRootCB : register(b0)
{
    uint  uWidth;
    uint  uHeight;
    uint  uReverseZ;
    uint  uFlags;        // bit0=csmActive, bit1=rtxReplaceMode, bit2=dxrShadowValid, bit3=pcssEnabled, bit4=prevLinDepthValid, bit5=writeCurLinDepth
    float uShadowDim;
    float uMotionScaleX;
    float uMotionScaleY;
    uint  uFrameIndex;
};

struct ScreenShadowFrameData
{
    row_major float4x4 csmViewProj[4];
    row_major float4x4 invViewProj;
    row_major float4x4 prevViewProjForCurrCamRel;
    float4   sunDirAndMaxDist;  // xyz=normalized sun dir, w=maxShadowDist
    float4   csmSplits;         // w=maxDist
    float4   shadowParams;      // x=enabled, y=bias, z=softness, w=shadowDim
    float4   rtxShadowParams;   // x=clarity, y=penumbraScale, z=dxrMaxDist, w=dxrBlendWeight
    float4   camNearFar;        // x=nearZ, y=farZ, z=avatarShadowFloorM (0.11 sharp SSSS / 0.32 legacy)
};

Texture2D<float>                       gDepth            : register(t0);
Texture2D<float4>                      gThinGBuf         : register(t1);
Texture2DArray<float>                  gCsmArray         : register(t2);
Texture2D<float4>                      gPrevDxrShadow    : register(t3);
Texture2D<float2>                      gVelocity         : register(t4);
StructuredBuffer<ScreenShadowFrameData> gShadowData      : register(t5);
Texture2D<float>                       gPrevLinDepth     : register(t6);
Texture2D<float4>                      gPrimaryAlbedo    : register(t7);
RWTexture2D<float>                     gOutShadowMask    : register(u0);
RWTexture2D<float>                     gOutCurLinDepth   : register(u1);

SamplerState                           sLinearClamp      : register(s0);
SamplerComparisonState                 sShadowCmp        : register(s1);

bool ssIsSkyDepth(float rawD)
{
    return (uReverseZ != 0u) ? (rawD <= 1e-6f) : (rawD >= 0.999999f);
}

float ssLinearizeDepth(float rawD, float nearZ, float farZ)
{
    const float nz = max(nearZ, 0.01f);
    const float fz = max(farZ, nz + 1.0f);
    const float denom = (uReverseZ != 0u)
        ? (rawD * (fz - nz) + nz)
        : (fz - rawD * (fz - nz));
    return (nz * fz) / max(denom, 1e-6f);
}

float3 ssDecodeOctahedral(float2 enc)
{
    float2 f = enc * 2.0f - 1.0f;
    float3 n = float3(f.x, f.y, 1.0f - abs(f.x) - abs(f.y));
    const float t = saturate(-n.z);
    n.xy += float2(n.x >= 0.0f ? -t : t, n.y >= 0.0f ? -t : t);
    return normalize(n);
}

float3 ssReconstructCamRel(float2 uv, float rawD, row_major float4x4 invVp)
{
    const float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    const float4 h = mul(invVp, float4(ndc, rawD, 1.0f));
    const float invW = (abs(h.w) > 1e-7f) ? rcp(h.w) : 1e7f;
    return h.xyz * invW;
}

float ssInterleavedGradientNoise(float2 px)
{
    return frac(52.9829189f * frac(dot(px, float2(0.06711056f, 0.00583715f))));
}

float2 ssVogelDisk(uint idx, uint count, float phi)
{
    const float r = sqrt((float(idx) + 0.5f) / float(count));
    const float theta = float(idx) * 2.39996323f + phi;
    float s = 0.0f;
    float c = 1.0f;
    sincos(theta, s, c);
    return float2(c, s) * r;
}

float ssSampleCascadePcss(
    float3 proj,
    row_major float4x4 csmVp,
    int cascadeIdx,
    float NdotL,
    float extraBias,
    float shadowDim,
    float2 screenPx,
    float clarityScale,
    float penumbraScale,
    bool allowPcss,
    bool isRiggedAvatar = false)
{
    const float2 uv = float2(proj.x * 0.5f + 0.5f, 0.5f - proj.y * 0.5f);
    const float invDim = rcp(max(shadowDim, 256.0f));
    const float margin = invDim * 2.5f;
    if (uv.x <= margin || uv.x >= 1.0f - margin || uv.y <= margin || uv.y >= 1.0f - margin ||
        proj.z <= 0.001f || proj.z >= 0.999f)
    {
        return 1.0f;
    }

    // World-meter texel-scaled bias derived directly from the active cascade matrix so grazing
    // vertical faces (stair risers, curved rims) stay free of moire acne stripes and texel cubes
    // at any RenderShadowResolutionScale (no 2048/shadowDim halving bug).
    const float cascadeInvRad = max(length(csmVp[0].xyz), 1e-4f);
    const float texelMeters = (2.0f * rcp(cascadeInvRad)) * invDim;
    const float zScaleNdcPerMeter = max(length(csmVp[2].xyz), 1e-6f);
    const float sinTheta = sqrt(max(1.0f - NdotL * NdotL, 0.0f));
    const float slopeFactor = min(sinTheta / max(NdotL, 0.22f), 2.5f);
    const float cascadeScale = (cascadeIdx == 0) ? 1.0f
        : ((cascadeIdx == 1) ? 0.55f : ((cascadeIdx == 2) ? 0.38f : 0.30f));
    const float rawBiasMeters = isRiggedAvatar
        ? max(texelMeters * (1.15f + 1.50f * slopeFactor) * cascadeScale + 0.004f, 0.008f)
        : max(texelMeters * (1.25f + 1.85f * slopeFactor) * cascadeScale + 0.008f, 0.012f);
    const float maxBiasMeters = (cascadeIdx == 0) ? 0.045f
        : ((cascadeIdx == 1) ? 0.085f : ((cascadeIdx == 2) ? 0.22f : 0.40f));
    const float biasMeters = min(rawBiasMeters, maxBiasMeters);
    const float baseBias = clamp(biasMeters * zScaleNdcPerMeter, 0.000025f, 0.0018f);
    const float cmpZ = saturate(proj.z - (baseBias + extraBias));
    const float blockerEps = max(baseBias * 0.65f, 0.00025f);
    const float clarityInv = clamp(rcp(max(clarityScale, 0.5f)), 0.35f, 1.5f);

    const float effPenumbra = clamp(penumbraScale, 0.0f, 2.5f);
    // 4.13: Honor Soft Sun Shadows (allowPcss) & Shadow Softness (penumbraScale) without RT too:
    // when Soft Sun Shadows is unchecked or Shadow Softness == 0, keep tight crisp hardware PCF.
    float filterTexels = allowPcss
        ? (((cascadeIdx == 0) ? 2.15f : ((cascadeIdx == 1) ? 1.85f : ((cascadeIdx == 2) ? 1.55f : 1.35f))) * clamp(effPenumbra, 0.45f, 2.25f))
        : ((cascadeIdx == 0) ? 1.05f : ((cascadeIdx == 1) ? 0.95f : 0.85f));
    filterTexels *= clarityInv;

    if (allowPcss && effPenumbra >= 0.05f && cascadeIdx < 3)
    {
        // R109: Coherent unrotated 8-tap blocker search + center texel load (no IGN rotation noise
        // and no bilinear depth smearing) over tighter radius so thin alpha-masked grass/foliage
        // shadows never miss all 8 sparse taps and strobe 1.0 <-> 0.4 under DLSS/TAA subpixel jitter.
        const float penSearchMul = clamp(effPenumbra, 0.35f, 1.50f);
        const float searchRadius = ((cascadeIdx == 0) ? 4.5f : ((cascadeIdx == 1) ? 3.5f : 2.75f)) * invDim * clarityInv;
        const float effSearchRadius = min(searchRadius * penSearchMul, 7.5f * invDim);
        const int maxTexelB = max(int(shadowDim) - 1, 0);
        float blockerSum = 0.0f;
        float blockerCount = 0.0f;
        const int2 centerPx = clamp(int2(uv * shadowDim), int2(0, 0), int2(maxTexelB, maxTexelB));
        const float centerOccD = gCsmArray.Load(int4(centerPx, cascadeIdx, 0));
        if (centerOccD < cmpZ - blockerEps)
        {
            blockerSum += centerOccD;
            blockerCount += 1.0f;
        }
        [unroll]
        for (uint bi = 0u; bi < 8u; ++bi)
        {
            const float2 bOff = ssVogelDisk(bi, 8u, 0.0f) * effSearchRadius;
            const float2 bUv = clamp(uv + bOff, float2(margin, margin), float2(1.0f - margin, 1.0f - margin));
            const int2 bPx = clamp(int2(bUv * shadowDim), int2(0, 0), int2(maxTexelB, maxTexelB));
            const float occD = gCsmArray.Load(int4(bPx, cascadeIdx, 0));
            if (occD < cmpZ - blockerEps)
            {
                blockerSum += occD;
                blockerCount += 1.0f;
            }
        }
        if (blockerCount < 0.5f)
        {
            if (!(isRiggedAvatar && cascadeIdx == 0) &&
                gCsmArray.SampleCmpLevelZero(sShadowCmp, float3(uv, float(cascadeIdx)), cmpZ) >= 0.999f)
            {
                return 1.0f;
            }
            filterTexels = 1.05f * clarityInv;
        }
        else
        {
            const float avgBlocker = blockerSum / blockerCount;
            const float penumbraNorm = saturate((cmpZ - avgBlocker) * ((cascadeIdx == 0) ? 46.0f : ((cascadeIdx == 1) ? 34.0f : 22.0f)));
            filterTexels = lerp(0.95f, (cascadeIdx == 0) ? 4.6f : ((cascadeIdx == 1) ? 3.5f : 2.6f), penumbraNorm) * clarityInv;
            filterTexels = min(filterTexels * clamp(effPenumbra, 0.25f, 1.65f), 7.5f);
        }
    }
    // Keep 16-tap unrotated Vogel PCF both Nyquist-dense and smooth on close-contact avatar skin shadows
    // when soft shadows are active, while still letting users disable Soft Sun Shadows cleanly.
    if (isRiggedAvatar && cascadeIdx == 0 && allowPcss && effPenumbra >= 0.05f)
    {
        filterTexels = clamp(filterTexels, 1.65f, max(2.35f, 2.35f * min(effPenumbra, 1.8f)));
    }

    const float filterRadius = filterTexels * invDim;
    float sumVis = 0.0f;
    if (cascadeIdx < 3)
    {
        // Wildfire R149: Unrotated coherent 16-tap Vogel hardware PCF (64 effective depth samples via 2x2
        // bilinear SampleCmpLevelZero) eliminates screen-space rotation shimmer on shadow edges during motion.
        [unroll]
        for (uint si = 0u; si < 16u; ++si)
        {
            const float2 sOff = ssVogelDisk(si, 16u, 0.0f) * filterRadius;
            const float2 sUv = clamp(uv + sOff, float2(margin, margin), float2(1.0f - margin, 1.0f - margin));
            sumVis += gCsmArray.SampleCmpLevelZero(sShadowCmp, float3(sUv, float(cascadeIdx)), cmpZ);
        }
        return sumVis * (1.0f / 16.0f);
    }
    [unroll]
    for (uint ci = 0u; ci < 8u; ++ci)
    {
        const float2 sOff = ssVogelDisk(ci, 8u, 0.0f) * filterRadius;
        const float2 sUv = clamp(uv + sOff, float2(margin, margin), float2(1.0f - margin, 1.0f - margin));
        sumVis += gCsmArray.SampleCmpLevelZero(sShadowCmp, float3(sUv, 3.0f), cmpZ);
    }
    return sumVis * 0.125f;
}
)"
R"(
[numthreads(8, 8, 1)]
void CSScreenSpaceSunShadowMaskMain(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= uWidth || dtid.y >= uHeight)
    {
        return;
    }
    const int2 px = int2(dtid.xy);
    const ScreenShadowFrameData fd = gShadowData[0];
    const float rawD = gDepth.Load(int3(px, 0));
    const bool isSky = ssIsSkyDepth(rawD);
    if ((uFlags & 32u) != 0u)
    {
        gOutCurLinDepth[px] = isSky ? 1e6f : ssLinearizeDepth(rawD, fd.camNearFar.x, fd.camNearFar.y);
    }
    if (isSky)
    {
        gOutShadowMask[px] = 1.0f;
        return;
    }

    if (fd.shadowParams.x < 0.5f || (uFlags & 1u) == 0u)
    {
        gOutShadowMask[px] = 1.0f;
        return;
    }

    const float2 invDims = float2(rcp(float(max(uWidth, 1u))), rcp(float(max(uHeight, 1u))));
    const float2 uv = (float2(px) + 0.5f) * invDims;
    const float3 worldCamRel = ssReconstructCamRel(uv, rawD, fd.invViewProj);
    const float camDist = length(worldCamRel);
    const float maxShadowDist = (fd.sunDirAndMaxDist.w > 20.0f) ? fd.sunDirAndMaxDist.w : 220.0f;
    if (!isfinite(camDist) || camDist >= maxShadowDist)
    {
        gOutShadowMask[px] = 1.0f;
        return;
    }

    const float4 gbuf = gThinGBuf.Load(int3(px, 0));
    const float3 N = ssDecodeOctahedral(gbuf.xy);
    const float3 L = fd.sunDirAndMaxDist.xyz;
    const float rawNdotL = dot(N, L);
    const float NdotL = saturate(rawNdotL);
    const bool isRiggedAvatar = ((uint(gPrimaryAlbedo.Load(int3(px, 0)).a * 255.0f + 0.5f) & 5u) == 5u);
    // Keep shadow visibility continuous across the dot(N, L) == 0 terminator in full shadow:
    // returning 1.0f for back-facing pixels injects fake unshadowed sunlight into skin SSS wrap,
    // envShadowAtten, IBL sun specular, and normal-mapped crevices. Evaluate smooth CSM across
    // rawNdotL == 0 with a C1-continuous world offset while terminatorConf fades DXR cleanly to 0.
    const float csmNdotL = max(abs(rawNdotL), 0.20f);
    const float smoothSunFace = saturate(rawNdotL * 4.0f);
    const float3 baseOffsetWS = N * (0.040f * smoothSunFace) + L * (0.022f + 0.016f * (1.0f - smoothSunFace));
    const float3 effBaseOffsetWS = isRiggedAvatar
        ? (N * (0.015f * smoothSunFace) + L * (0.010f + 0.008f * (1.0f - smoothSunFace)))
        : baseOffsetWS;
    const float offsetScales[4] = { 0.65f, 0.85f, 1.40f, 2.00f };
    const float cascadeExtraBiases[4] = { 0.0f, 0.00003f, 0.00008f, 0.00015f };
    float3 csmProjs[4];
    float  csmMaxHalf[4];
    bool   csmValid[4];
    [unroll]
    for (int ci = 0; ci < 4; ++ci)
    {
        const float3 samplePos = worldCamRel + effBaseOffsetWS * offsetScales[ci];
        const float4 pr4 = mul(fd.csmViewProj[ci], float4(samplePos, 1.0f));
        const float3 pr = pr4.xyz;
        const float2 cuv = float2(pr.x * 0.5f + 0.5f, 0.5f - pr.y * 0.5f);
        const float mh = max(abs(cuv.x - 0.5f), abs(cuv.y - 0.5f));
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
        gOutShadowMask[px] = 1.0f;
        return;
    }

    const float shadowDim = max(uShadowDim, 256.0f);
    const float clarityScale = clamp(fd.rtxShadowParams.x, 0.5f, 4.0f);
    const float penumbraScale = clamp(fd.rtxShadowParams.y, 0.0f, 2.5f);
    const bool allowPcss = ((uFlags & 8u) != 0u);

    float vis = ssSampleCascadePcss(
        csmProjs[sel], fd.csmViewProj[sel], sel, csmNdotL, cascadeExtraBiases[sel], shadowDim, float2(px), clarityScale, penumbraScale, allowPcss, isRiggedAvatar);
    if (sel < 3 && csmMaxHalf[sel] > 0.432f)
    {
        const int nextIdx = sel + 1;
        if (csmMaxHalf[nextIdx] < 0.495f && csmProjs[nextIdx].z > 0.001f && csmProjs[nextIdx].z < 0.999f)
        {
            const float visNext = ssSampleCascadePcss(
                csmProjs[nextIdx], fd.csmViewProj[nextIdx], nextIdx, csmNdotL, cascadeExtraBiases[nextIdx], shadowDim, float2(px), clarityScale, penumbraScale, allowPcss, isRiggedAvatar);
            const float blendT = smoothstep(0.432f, 0.480f, csmMaxHalf[sel]);
            vis = lerp(vis, visNext, blendT);
        }
    }

    // Current-frame zero-lag DXR sun shadow fusion (Alternativ A, uFlags & 64u):
    // gPrevDxrShadow holds THIS frame's pre-lit R16G16_FLOAT (shadowVis, signedShadowHitT) rendered
    // from exact current-frame depth + TLAS, so zero velocity reprojection or disocclusion heuristics apply.
    const float dxrMaxDist = max(fd.rtxShadowParams.z, 32.0f);
    if (((uFlags & 64u) != 0u) && camDist < dxrMaxDist)
    {
        const int2 maxPx = int2(max(int(uWidth) - 1, 0), max(int(uHeight) - 1, 0));
        const float2 centerRG = gPrevDxrShadow.Load(int3(px, 0)).rg;
        const float dxrCenter = saturate(centerRG.r);
        const float centerHitT = abs(centerRG.g);
        const float depthTol = max(camDist * 0.030f, 0.06f);
        float nbSum = 0.0f;
        float nbWSum = 0.0f;
        float nbMin = 1.0f;
        float nbMax = 0.0f;
        float dxrMin = dxrCenter;
        float dxrMax = dxrCenter;
        float blockerHitTSum = (centerHitT > 0.01f) ? (centerHitT * 2.0f) : 0.0f;
        float blockerHitTWSum = (centerHitT > 0.01f) ? 2.0f : 0.0f;
        [unroll]
        for (int oy = -1; oy <= 1; ++oy)
        {
            [unroll]
            for (int ox = -1; ox <= 1; ++ox)
            {
                if (ox == 0 && oy == 0)
                {
                    continue;
                }
                const int2 nbPx = clamp(px + int2(ox, oy), int2(0, 0), maxPx);
                const float nbRawD = gDepth.Load(int3(nbPx, 0));
                if (ssIsSkyDepth(nbRawD))
                {
                    continue;
                }
                const float nbDist = length(ssReconstructCamRel((float2(nbPx) + 0.5f) * invDims, nbRawD, fd.invViewProj));
                if (abs(nbDist - camDist) > depthTol)
                {
                    continue;
                }
                const float3 nbN = ssDecodeOctahedral(gThinGBuf.Load(int3(nbPx, 0)).xy);
                const float nAlign = dot(nbN, N);
                if (nAlign < 0.56f)
                {
                    continue;
                }
                const float2 nbRG = gPrevDxrShadow.Load(int3(nbPx, 0)).rg;
                const float nbVis = saturate(nbRG.r);
                const float nbHitT = abs(nbRG.g);
                const float wSp = ((ox == 0) || (oy == 0)) ? 1.0f : 0.70f;
                const float wNb = wSp * saturate((nAlign - 0.56f) * 2.27f);
                if (wNb <= 1e-4f)
                {
                    continue;
                }
                nbSum += nbVis * wNb;
                nbWSum += wNb;
                if (nbHitT > 0.01f)
                {
                    blockerHitTSum += nbHitT * wNb;
                    blockerHitTWSum += wNb;
                }
                nbMin = min(nbMin, nbVis);
                nbMax = max(nbMax, nbVis);
                dxrMin = min(dxrMin, nbVis);
                dxrMax = max(dxrMax, nbVis);
            }
        }
        float effCenter = dxrCenter;
        if (nbWSum >= 1.5f)
        {
            const float clampedCenter = clamp(dxrCenter, nbMin, nbMax);
            const float outlierDist = abs(dxrCenter - clampedCenter);
            if (outlierDist > 0.12f)
            {
                effCenter = lerp(dxrCenter, clampedCenter, smoothstep(0.12f, 0.42f, outlierDist));
            }
            const float dxrNbMean = nbSum / nbWSum;
            const float centerSpike = abs(effCenter - dxrNbMean);
            const float nbSpreadLocal = saturate(dxrMax - dxrMin);
            const float despikeLo = lerp(0.55f, 0.42f, smoothstep(0.30f, 0.70f, nbSpreadLocal));
            const float despikeHi = lerp(0.82f, 0.70f, smoothstep(0.30f, 0.70f, nbSpreadLocal));
            effCenter = lerp(effCenter, dxrNbMean, smoothstep(despikeLo, despikeHi, centerSpike));
        }
        float dxrVis = saturate((effCenter * 2.0f + nbSum) / max(2.0f + nbWSum, 1e-4f));
        const float curPenScale = clamp(fd.rtxShadowParams.y, 0.0f, 2.5f);
        const float localPenSpread = saturate(dxrMax - dxrMin);
        bool nearPenumbraEdge = (dxrVis < 0.995f || localPenSpread > 0.005f || blockerHitTWSum > 1e-4f);
        if (!nearPenumbraEdge && curPenScale > 0.05f && camDist < dxrMaxDist * 0.85f)
        {
            static const int2 kCurFastProbes[8] = {
                int2(7, 0), int2(-7, 0), int2(0, 7), int2(0, -7),
                int2(5, 5), int2(-5, 5), int2(5, -5), int2(-5, -5)
            };
            [unroll]
            for (uint fi = 0u; fi < 8u; ++fi)
            {
                const int2 fp = clamp(px + kCurFastProbes[fi], int2(0, 0), maxPx);
                const float fpRawD = gDepth.Load(int3(fp, 0));
                if (ssIsSkyDepth(fpRawD))
                {
                    continue;
                }
                const float fpDist = length(ssReconstructCamRel((float2(fp) + 0.5f) * invDims, fpRawD, fd.invViewProj));
                if (abs(fpDist - camDist) > depthTol * 2.0f)
                {
                    continue;
                }
                const float2 fSh = gPrevDxrShadow.Load(int3(fp, 0)).rg;
                if (fSh.x < 0.99f || abs(fSh.y) > 0.01f)
                {
                    nearPenumbraEdge = true;
                    break;
                }
            }
        }
        if (curPenScale > 0.05f && nearPenumbraEdge)
        {
            float blockerHitT = (blockerHitTWSum > 1e-4f) ? (blockerHitTSum / blockerHitTWSum) : 0.0f;
            if (blockerHitT <= 0.01f)
            {
                static const int2 kCurPenProbes[12] = {
                    int2(4, 0), int2(-4, 0), int2(0, 4), int2(0, -4),
                    int2(8, 0), int2(-8, 0), int2(0, 8), int2(0, -8),
                    int2(6, 6), int2(-6, 6), int2(6, -6), int2(-6, -6)
                };
                [unroll]
                for (uint pi = 0u; pi < 12u; ++pi)
                {
                    const int2 pPx = clamp(px + kCurPenProbes[pi], int2(0, 0), maxPx);
                    const float pRawD = gDepth.Load(int3(pPx, 0));
                    if (!ssIsSkyDepth(pRawD))
                    {
                        const float pDist = length(ssReconstructCamRel((float2(pPx) + 0.5f) * invDims, pRawD, fd.invViewProj));
                        if (abs(pDist - camDist) <= depthTol * 2.0f)
                        {
                            const float pHitT = abs(gPrevDxrShadow.Load(int3(pPx, 0)).g);
                            if (pHitT > blockerHitT)
                            {
                                blockerHitT = pHitT;
                            }
                        }
                    }
                }
            }
            const uint surface = uint(gPrimaryAlbedo.Load(int3(px, 0)).a * 255.0f + 0.5f);
            if (blockerHitT > 0.01f && (surface & 5u) == 5u)
            {
                const bool isLegacyGuessAvatar = ((surface & 2u) == 0u) && (((surface >> 6u) & 3u) == 2u);
                const float avatarFloorM = (fd.camNearFar.z > 0.01f) ? fd.camNearFar.z : 0.11f;
                blockerHitT = max(blockerHitT, isLegacyGuessAvatar ? 0.32f : avatarFloorM);
            }
            if (blockerHitT > 0.04f)
            {
                const float sunTanHalfAngle = tan(0.45f * curPenScale * 0.01745329f);
                const float3 posRight = ssReconstructCamRel(uv + float2(invDims.x, 0.0f), rawD, fd.invViewProj);
                const float pxWorldSize = max(length(posRight - worldCamRel), 1e-4f);
                const float blurPx = clamp((blockerHitT * sunTanHalfAngle) / pxWorldSize, 0.0f, 8.0f);
                if (blurPx > 0.35f)
                {
                    const float penRot = frac(52.9829189f * frac(dot(float2(px), float2(0.06711056f, 0.00583715f)))) * 6.2831853f;
                    float penSum = dxrVis * 1.15f;
                    float penWSum = 1.15f;
                    const float wideDepthTol = max(depthTol * 2.0f, camDist * 0.05f);
                    [unroll]
                    for (uint ti = 0u; ti < 12u; ++ti)
                    {
                        const float2 vOff = ssVogelDisk(ti, 12u, penRot);
                        const int2 tapPx = clamp(px + int2(round(vOff * blurPx)), int2(0, 0), maxPx);
                        const float tapRawD = gDepth.Load(int3(tapPx, 0));
                        if (ssIsSkyDepth(tapRawD))
                        {
                            continue;
                        }
                        const float tapDist = length(ssReconstructCamRel((float2(tapPx) + 0.5f) * invDims, tapRawD, fd.invViewProj));
                        const float tapDepthErr = abs(tapDist - camDist);
                        if (tapDepthErr > wideDepthTol)
                        {
                            continue;
                        }
                        const float3 tapN = ssDecodeOctahedral(gThinGBuf.Load(int3(tapPx, 0)).xy);
                        const float tapNAlign = dot(tapN, N);
                        if (tapNAlign < 0.62f)
                        {
                            continue;
                        }
                        const float tapVis = saturate(gPrevDxrShadow.Load(int3(tapPx, 0)).r);
                        const float r2 = dot(vOff, vOff);
                        const float wTap = exp(-1.6f * r2) * (1.0f - smoothstep(wideDepthTol * 0.4f, wideDepthTol, tapDepthErr)) * saturate((tapNAlign - 0.62f) * 2.63f);
                        penSum += tapVis * wTap;
                        penWSum += wTap;
                    }
                    const float softVis = saturate(penSum / max(penWSum, 1e-4f));
                    dxrVis = lerp(dxrVis, softVis, smoothstep(0.35f, 1.6f, blurPx));
                }
            }
        }
        const float distFade = 1.0f - smoothstep(dxrMaxDist * 0.78f, dxrMaxDist, camDist);
        const float terminatorConf = isRiggedAvatar
            ? smoothstep(0.004f, 0.055f, NdotL)
            : smoothstep(0.02f, 0.14f, NdotL);
        const float dxrW = saturate(distFade * terminatorConf * clamp(fd.rtxShadowParams.w, 0.0f, 1.0f));
        vis = lerp(vis, dxrVis, dxrW);
    }
    // Legacy 1-frame-lagged velocity-reprojected DXR path (retained for FIREDODO_D3D12_SPLIT_DXR_SUN_SHADOW=0 A/B).
    else if (((uFlags & 4u) != 0u) && camDist < dxrMaxDist)
    {
)"
R"(
        const float2 velPx = gVelocity.Load(int3(px, 0));
        const float2 prevUv = uv + velPx * float2(uMotionScaleX, uMotionScaleY);
        if (prevUv.x > 0.002f && prevUv.x < 0.998f && prevUv.y > 0.002f && prevUv.y < 0.998f)
        {
            const int2 maxPx = int2(max(int(uWidth) - 1, 0), max(int(uHeight) - 1, 0));
            const float2 dimsF = float2(float(uWidth), float(uHeight));
            const float2 prevTexelPos = prevUv * dimsF - 0.5f;
            const int2 prevBasePx = int2(floor(prevTexelPos));
            const float2 prevFrac = saturate(prevTexelPos - float2(prevBasePx));

            // Wildfire R150 + R158 + R159c: Depth-aware bilateral 2x2 reprojection of gPrevDxrShadow
            // against gPrevLinDepth so overlapping foreground/background silhouettes NEVER bleed shadows
            // across depth discontinuities or strobe under Halton sub-pixel jitter.
            const bool hasPrevLinDepth = ((uFlags & 16u) != 0u);
            float expectedPrevLinZ = 0.0f;
            float zTolLo = 0.09f;
            float zTolHi = 0.28f;
            float depthDisoccStab = 1.0f;
            const int2 prevPtPx = clamp(int2(prevUv * dimsF), int2(0, 0), maxPx);
            const float2 prevPtRG = gPrevDxrShadow.Load(int3(prevPtPx, 0)).rg;
            float dxrCenter = saturate(gPrevDxrShadow.SampleLevel(sLinearClamp, prevUv, 0.0f).r);
            float centerHitT = abs(prevPtRG.g);
            bool prevDepthReady = false;
            if (hasPrevLinDepth)
            {
                const float4 prevClip = mul(fd.prevViewProjForCurrCamRel, float4(worldCamRel, 1.0f));
                expectedPrevLinZ = prevClip.w;
                if (!isfinite(expectedPrevLinZ) || expectedPrevLinZ <= 1e-3f)
                {
                    depthDisoccStab = 0.0f;
                }
                else
                {
                    const float surfNdotV = saturate(abs(dot(N, -worldCamRel * rcp(max(camDist, 1e-4f)))));
                    const float grazingSlopeZ = expectedPrevLinZ * clamp(rcp(max(surfNdotV, 0.25f)) - 1.0f, 0.0f, 3.0f) * 0.012f;
                    zTolLo = max(expectedPrevLinZ * 0.012f, 0.025f) + grazingSlopeZ * 0.5f;
                    zTolHi = max(expectedPrevLinZ * 0.030f, 0.065f) + grazingSlopeZ;
                    if (isRiggedAvatar)
                    {
                        // Motion-tracked rigged avatars move relative to prevViewProjForCurrCamRel
                        // (walking/running/limbs shift ~7-15 cm/frame at 30-50 fps); widen depth
                        // tolerance so moving limbs do not trip foreground-occlusion rejection and
                        // strobe between 1-frame-lagged DXR and current-frame CSM shadows.
                        zTolLo = max(zTolLo, max(expectedPrevLinZ * 0.045f, 0.14f));
                        zTolHi = max(zTolHi, max(expectedPrevLinZ * 0.095f, 0.30f));
                    }
                    float bestZErr = 1e9f;
                    float bestCornerVis = dxrCenter;
                    float bestCornerHitT = centerHitT;
                    float bilinSum = 0.0f;
                    float bilinWSum = 0.0f;
                    float hitTSum = 0.0f;
                    float hitTWSum = 0.0f;
                    bool anyValidPrevZ = false;
                    bool anyCornerFgOcc = false;
                    [unroll]
                    for (int dy = 0; dy <= 1; ++dy)
                    {
                        const float wy = (dy == 0) ? (1.0f - prevFrac.y) : prevFrac.y;
                        [unroll]
                        for (int dx = 0; dx <= 1; ++dx)
                        {
                            const float wx = (dx == 0) ? (1.0f - prevFrac.x) : prevFrac.x;
                            const int2 sp = clamp(prevBasePx + int2(dx, dy), int2(0, 0), maxPx);
                            const float pz = gPrevLinDepth.Load(int3(sp, 0));
                            if (isfinite(pz) && pz > 1e-3f && pz < 1e5f)
                            {
                                if (pz < expectedPrevLinZ - zTolHi)
                                {
                                    anyCornerFgOcc = true;
                                }
                                const float zErr = abs(pz - expectedPrevLinZ);
                                const float2 cornerRG = gPrevDxrShadow.Load(int3(sp, 0)).rg;
                                const float cornerVis = saturate(cornerRG.r);
                                const float cornerHitT = abs(cornerRG.g);
                                if (zErr < bestZErr)
                                {
                                    bestZErr = zErr;
                                    bestCornerVis = cornerVis;
                                    bestCornerHitT = cornerHitT;
                                }
                                anyValidPrevZ = true;
                                const float zMatchW = 1.0f - smoothstep(zTolLo, zTolHi, zErr);
                                const float wCorner = wx * wy * zMatchW;
                                bilinSum += cornerVis * wCorner;
                                bilinWSum += wCorner;
                                if (cornerHitT > 0.01f)
                                {
                                    hitTSum += cornerHitT * wCorner;
                                    hitTWSum += wCorner;
                                }
                            }
                        }
                    }
                    if (!anyValidPrevZ)
                    {
                        depthDisoccStab = 0.0f;
                    }
                    else
                    {
                        depthDisoccStab = 1.0f - smoothstep(zTolLo, zTolHi, bestZErr);
                        if (anyCornerFgOcc)
                        {
                            depthDisoccStab *= smoothstep(0.15f, 0.65f, bilinWSum);
                        }
                        if (bilinWSum > 1e-4f)
                        {
                            dxrCenter = saturate(bilinSum / bilinWSum);
                            centerHitT = (hitTWSum > 1e-4f) ? (hitTSum / hitTWSum) : 0.0f;
                        }
                        else if (!anyCornerFgOcc && bestZErr < zTolHi)
                        {
                            dxrCenter = bestCornerVis;
                            centerHitT = bestCornerHitT;
                        }
                        else
                        {
                            depthDisoccStab = 0.0f;
                        }
                        prevDepthReady = true;
                    }
                }
            }

            const float depthTol = max(camDist * 0.030f, 0.06f);
)"
R"(
            float nbSum = 0.0f;
            float nbWSum = 0.0f;
            float nbMin = 1.0f;
            float nbMax = 0.0f;
            float dxrMin = dxrCenter;
            float dxrMax = dxrCenter;
            float velDiffMax = 0.0f;
            float blockerHitTSum = (centerHitT > 0.01f) ? (centerHitT * 2.0f) : 0.0f;
            float blockerHitTWSum = (centerHitT > 0.01f) ? 2.0f : 0.0f;
            uint depthRejectedNbCount = 0u;
            [unroll]
            for (int oy = -1; oy <= 1; ++oy)
            {
                [unroll]
                for (int ox = -1; ox <= 1; ++ox)
                {
                    if (ox == 0 && oy == 0)
                    {
                        continue;
                    }
                    const int2 nbPx = clamp(px + int2(ox, oy), int2(0, 0), maxPx);
                    const float nbRawD = gDepth.Load(int3(nbPx, 0));
                    if (ssIsSkyDepth(nbRawD))
                    {
                        ++depthRejectedNbCount;
                        continue;
                    }
                    const float2 nbUv = (float2(nbPx) + 0.5f) * invDims;
                    const float nbDist = length(ssReconstructCamRel(nbUv, nbRawD, fd.invViewProj));
                    const float nbDepthDelta = abs(nbDist - camDist);
                    if (nbDepthDelta > depthTol)
                    {
                        ++depthRejectedNbCount;
                        continue;
                    }
                    // Accumulate neighbor velocity contrast only on depth-continuous same-surface neighbors
                    // so a walking avatar silhouette never inherits background scroll velocity 8m behind it.
                    const float2 nbVelPx = gVelocity.Load(int3(nbPx, 0));
                    velDiffMax = max(velDiffMax, length(nbVelPx - velPx));
                    // Wildfire R159f: Do not count normal-map bump variations on continuous floors/cobblestones
                    // as geometric silhouette disocclusions (which collapsed silEdgeStab & dxrW close to the camera).
                    const float3 nbN = ssDecodeOctahedral(gThinGBuf.Load(int3(nbPx, 0)).xy);
                    const float nAlign = dot(nbN, N);
                    if (nAlign < 0.56f)
                    {
                        continue;
                    }
                    float nbVis = dxrCenter;
                    float nbHitT = 0.0f;
                    float nbPrevDepthW = 1.0f;
                    if (prevDepthReady)
                    {
                        // Sub-pixel bilinear 2x2 depth-validated reprojection for every 3x3 neighbor eliminates
                        // +-1 px Halton jitter snapping of the bilateral filter stencil on sharp shadow edges.
                        const int2 nbBasePrevPx = prevBasePx + int2(ox, oy);
                        const float nbExpectedPrevZ = max(expectedPrevLinZ + (nbDist - camDist), 1e-3f);
                        const float nbZTolLo = zTolLo + nbDepthDelta * 0.5f;
                        const float nbZTolHi = zTolHi + nbDepthDelta;
                        float nbBilinSum = 0.0f;
                        float nbBilinWSum = 0.0f;
                        float nbHitSum = 0.0f;
                        float nbHitWSum = 0.0f;
                        [unroll]
                        for (int cdy = 0; cdy <= 1; ++cdy)
                        {
                            const float cwy = (cdy == 0) ? (1.0f - prevFrac.y) : prevFrac.y;
                            [unroll]
                            for (int cdx = 0; cdx <= 1; ++cdx)
                            {
                                const float cwx = (cdx == 0) ? (1.0f - prevFrac.x) : prevFrac.x;
                                const int2 nbPrevPx = clamp(nbBasePrevPx + int2(cdx, cdy), int2(0, 0), maxPx);
                                const float nbPrevZ = gPrevLinDepth.Load(int3(nbPrevPx, 0));
                                if (!isfinite(nbPrevZ) || nbPrevZ <= 1e-3f || nbPrevZ >= 1e5f)
                                {
                                    continue;
                                }
                                const float nbPrevErr = abs(nbPrevZ - nbExpectedPrevZ);
                                if (nbPrevErr >= nbZTolHi)
                                {
                                    continue;
                                }
                                const float cDepthW = 1.0f - smoothstep(nbZTolLo, nbZTolHi, nbPrevErr);
                                const float cW = cwx * cwy * cDepthW;
                                const float2 nbRG = gPrevDxrShadow.Load(int3(nbPrevPx, 0)).rg;
                                const float nbAbsHitT = abs(nbRG.g);
                                nbBilinSum += saturate(nbRG.r) * cW;
                                nbBilinWSum += cW;
                                if (nbAbsHitT > 0.01f)
                                {
                                    nbHitSum += nbAbsHitT * cW;
                                    nbHitWSum += cW;
                                }
                            }
                        }
                        if (nbBilinWSum <= 1e-4f)
                        {
                            continue;
                        }
                        nbVis = saturate(nbBilinSum / nbBilinWSum);
                        nbHitT = (nbHitWSum > 1e-4f) ? (nbHitSum / nbHitWSum) : 0.0f;
                        nbPrevDepthW = saturate(nbBilinWSum);
                    }
                    else
                    {
                        const float2 nbPrevUv = clamp(prevUv + float2(float(ox), float(oy)) * invDims, 0.001f, 0.999f);
                        const int2 nbPrevPtPx = clamp(int2(nbPrevUv * dimsF), int2(0, 0), maxPx);
                        const float2 nbPtRG = gPrevDxrShadow.Load(int3(nbPrevPtPx, 0)).rg;
                        nbVis = saturate(gPrevDxrShadow.SampleLevel(sLinearClamp, nbPrevUv, 0.0f).r);
                        nbHitT = abs(nbPtRG.g);
                    }
                    const float wSp = ((ox == 0) || (oy == 0)) ? 1.0f : 0.70f;
                    const float wNb = wSp * nbPrevDepthW * saturate((nAlign - 0.56f) * 2.27f);
                    if (wNb <= 1e-4f)
                    {
                        continue;
                    }
                    nbSum += nbVis * wNb;
                    nbWSum += wNb;
                    if (nbHitT > 0.01f)
                    {
                        blockerHitTSum += nbHitT * wNb;
                        blockerHitTWSum += wNb;
                    }
                    nbMin = min(nbMin, nbVis);
                    nbMax = max(nbMax, nbVis);
                    dxrMin = min(dxrMin, nbVis);
                    dxrMax = max(dxrMax, nbVis);
                }
            }
)"
R"(
            // Wildfire R151 + BUG-08: Structure-preserving outlier-envelope & pinhole despiker eliminates
            // isolated 1-pixel Halton/foliage strobes while keeping straight architectural shadow edges razor-sharp.
            float effCenter = dxrCenter;
            if (nbWSum >= 1.5f)
            {
                const float clampedCenter = clamp(dxrCenter, nbMin, nbMax);
                const float outlierDist = abs(dxrCenter - clampedCenter);
                if (outlierDist > 0.12f)
                {
                    effCenter = lerp(dxrCenter, clampedCenter, smoothstep(0.12f, 0.42f, outlierDist));
                }
                const float dxrNbMean = nbSum / nbWSum;
                const float centerSpike = abs(effCenter - dxrNbMean);
                const float nbSpreadLocal = saturate(dxrMax - dxrMin);
                const float despikeLo = lerp(0.55f, 0.42f, smoothstep(0.30f, 0.70f, nbSpreadLocal));
                const float despikeHi = lerp(0.82f, 0.70f, smoothstep(0.30f, 0.70f, nbSpreadLocal));
                effCenter = lerp(effCenter, dxrNbMean, smoothstep(despikeLo, despikeHi, centerSpike));
            }
            const float dxrSum = effCenter * 2.0f + nbSum;
            const float dxrWSum = 2.0f + nbWSum;
            float dxrVis = saturate(dxrSum / max(dxrWSum, 1e-4f));
            // Paket 5 + Physical Solar Penumbra Tuning: Contact-hardening SIGMA / Ray-Traced PCSS spatial
            // penumbra filter driven by RenderRTXShadowPenumbra (fd.rtxShadowParams.y) and per-pixel blocker
            // distance (abs(gPrevDxrShadow.g)), using true physical solar half-angle + IGN disk rotation.
            const float penumbraScale = clamp(fd.rtxShadowParams.y, 0.0f, 2.5f);
            const float zoomPrevScale = prevDepthReady ? clamp(camDist / max(expectedPrevLinZ, 0.05f), 0.5f, 2.0f) : 1.0f;
            const float localPenSpread = saturate(dxrMax - dxrMin);
            bool nearPenumbraEdge = (dxrVis < 0.995f || localPenSpread > 0.005f || blockerHitTWSum > 1e-4f);
            if (!nearPenumbraEdge && penumbraScale > 0.05f && camDist < dxrMaxDist * 0.85f)
            {
                // Fast 8-tap isotropic +-7px probe (cardinals +-7px + diagonals +-5px = 7.07px) so lit
                // pixels out to the full max blurPx=8px Vogel disk radius enter penumbra filtering cleanly
                // without pulling blockers across foreground depth discontinuities during fast camera zoom.
                static const int2 kPenFastProbes[8] = {
                    int2(7, 0), int2(-7, 0), int2(0, 7), int2(0, -7),
                    int2(5, 5), int2(-5, 5), int2(5, -5), int2(-5, -5)
                };
                [unroll]
                for (uint fi = 0u; fi < 8u; ++fi)
                {
                    const int2 fp = clamp(prevBasePx + int2(round(float2(kPenFastProbes[fi]) * zoomPrevScale)), int2(0, 0), maxPx);
                    if (prevDepthReady)
                    {
                        const float fpZ = gPrevLinDepth.Load(int3(fp, 0));
                        if (!isfinite(fpZ) || abs(fpZ - expectedPrevLinZ) > zTolHi * 1.25f)
                        {
                            continue;
                        }
                    }
                    const float2 fSh = gPrevDxrShadow.Load(int3(fp, 0)).rg;
                    if (fSh.x < 0.99f || abs(fSh.y) > 0.01f)
                    {
                        nearPenumbraEdge = true;
                        break;
                    }
                }
            }
            if (penumbraScale > 0.05f && nearPenumbraEdge)
            {
                float blockerHitT = (blockerHitTWSum > 1e-4f) ? (blockerHitTSum / blockerHitTWSum) : 0.0f;
                if (blockerHitT <= 0.01f)
                {
                    // Probe 12 isotropic directions out to 8px (matching max blurPx=8px) so the lit side
                    // of a soft penumbra detects nearby blockers with C0-continuous falloff at every angle,
                    // depth-validated against gPrevLinDepth so foreground furniture never bleeds blockerHitT.
                    static const int2 kPenProbes[12] = {
                        int2(4, 0), int2(-4, 0), int2(0, 4), int2(0, -4),
                        int2(8, 0), int2(-8, 0), int2(0, 8), int2(0, -8),
                        int2(6, 6), int2(-6, 6), int2(6, -6), int2(-6, -6)
                    };
                    [unroll]
                    for (uint pi = 0u; pi < 12u; ++pi)
                    {
                        const int2 pPx = clamp(px + kPenProbes[pi], int2(0, 0), maxPx);
                        const float pRawD = gDepth.Load(int3(pPx, 0));
                        if (!ssIsSkyDepth(pRawD))
                        {
                            const float pDist = length(ssReconstructCamRel((float2(pPx) + 0.5f) * invDims, pRawD, fd.invViewProj));
                            if (abs(pDist - camDist) <= depthTol * 2.0f)
                            {
                                const int2 pPrev = clamp(prevBasePx + int2(round(float2(kPenProbes[pi]) * zoomPrevScale)), int2(0, 0), maxPx);
                                if (prevDepthReady)
                                {
                                    const float pPrevZ = gPrevLinDepth.Load(int3(pPrev, 0));
                                    const float pExpZ = max(expectedPrevLinZ + (pDist - camDist), 1e-3f);
                                    if (!isfinite(pPrevZ) || abs(pPrevZ - pExpZ) > zTolHi * 1.25f)
                                    {
                                        continue;
                                    }
                                }
                                const float pHitT = abs(gPrevDxrShadow.Load(int3(pPrev, 0)).g);
                                if (pHitT > blockerHitT)
                                {
                                    blockerHitT = pHitT;
                                }
                            }
                        }
                    }
                }
                // Light spreads a few mm sideways in skin; keep the old 2.5 mm (0.32 m) floor on unknown non-PBR
                // Guess avatars (where SSSS does not run), and use the tighter ~0.86 mm (0.11 m) floor on BoM/PBR
                // avatars (and clothing worn on them) so SSSS renders the chromatic red/blue edge cleanly.
                const uint surface = uint(gPrimaryAlbedo.Load(int3(px, 0)).a * 255.0f + 0.5f);
                if (blockerHitT > 0.01f && (surface & 5u) == 5u) // 1 = valid, 4 = avatar
                {
                    const bool isLegacyGuessAvatar = ((surface & 2u) == 0u) && (((surface >> 6u) & 3u) == 2u);
                    const float avatarFloorM = (fd.camNearFar.z > 0.01f) ? fd.camNearFar.z : 0.11f;
                    blockerHitT = max(blockerHitT, isLegacyGuessAvatar ? 0.32f : avatarFloorM);
                }
                if (blockerHitT > 0.04f)
                {
                    // Slightly fuller contact-hardening solar penumbra (0.45 deg * penumbraScale,
                    // ~0.34 deg at default 0.75) keeps close contacts crisp while softening elevated
                    // foliage canopies smoothly with deterministic shadowRayDir (zero 1-spp grain/flicker).
                    const float sunTanHalfAngle = tan(0.45f * penumbraScale * 0.01745329f);
                    const float3 posRight = ssReconstructCamRel(uv + float2(invDims.x, 0.0f), rawD, fd.invViewProj);
                    const float pxWorldSize = max(length(posRight - worldCamRel), 1e-4f);
                    const float blurPx = clamp((blockerHitT * sunTanHalfAngle) / pxWorldSize, 0.0f, 8.0f);
                    if (blurPx > 0.35f)
                    {
                        const float penRot = frac(52.9829189f * frac(dot(float2(px), float2(0.06711056f, 0.00583715f)))) * 6.2831853f;
                        float penSum = dxrVis * 1.15f;
                        float penWSum = 1.15f;
                        const float wideDepthTol = max(depthTol * 2.0f, camDist * 0.05f);
                        [unroll]
                        for (uint ti = 0u; ti < 12u; ++ti)
                        {
                            const float2 vOff = ssVogelDisk(ti, 12u, penRot);
                            const float2 pxOff = vOff * blurPx;
                            const int2 tapPx = clamp(px + int2(round(pxOff)), int2(0, 0), maxPx);
                            const float tapRawD = gDepth.Load(int3(tapPx, 0));
                            if (ssIsSkyDepth(tapRawD))
                            {
                                continue;
                            }
                            const float tapDist = length(ssReconstructCamRel((float2(tapPx) + 0.5f) * invDims, tapRawD, fd.invViewProj));
                            const float tapDepthErr = abs(tapDist - camDist);
                            if (tapDepthErr > wideDepthTol)
                            {
                                continue;
                            }
                            const float3 tapN = ssDecodeOctahedral(gThinGBuf.Load(int3(tapPx, 0)).xy);
                            const float tapNAlign = dot(tapN, N);
                            if (tapNAlign < 0.62f)
                            {
                                continue;
                            }
                            const float2 tapPrevUv = clamp(prevUv + (pxOff * zoomPrevScale) * invDims, 0.002f, 0.998f);
                            float tapVis = 0.0f;
                            if (prevDepthReady)
                            {
                                const float2 tapPrevPos = tapPrevUv * dimsF - 0.5f;
                                const int2 tapBasePx = int2(floor(tapPrevPos));
                                const float2 tapFrac = saturate(tapPrevPos - float2(tapBasePx));
                                const float tapExpZ = max(expectedPrevLinZ + (tapDist - camDist), 1e-3f);
                                const float tapZTol = zTolHi;
                                float tbSum = 0.0f;
                                float tbWSum = 0.0f;
                                [unroll]
                                for (int tdy = 0; tdy <= 1; ++tdy)
                                {
                                    const float twy = (tdy == 0) ? (1.0f - tapFrac.y) : tapFrac.y;
                                    [unroll]
                                    for (int tdx = 0; tdx <= 1; ++tdx)
                                    {
                                        const float twx = (tdx == 0) ? (1.0f - tapFrac.x) : tapFrac.x;
                                        const int2 tsp = clamp(tapBasePx + int2(tdx, tdy), int2(0, 0), maxPx);
                                        const float tspZ = gPrevLinDepth.Load(int3(tsp, 0));
                                        if (isfinite(tspZ) && abs(tspZ - tapExpZ) <= tapZTol)
                                        {
                                            const float tw = twx * twy;
                                            tbSum += saturate(gPrevDxrShadow.Load(int3(tsp, 0)).r) * tw;
                                            tbWSum += tw;
                                        }
                                    }
                                }
                                if (tbWSum <= 1e-4f)
                                {
                                    continue;
                                }
                                tapVis = saturate(tbSum / tbWSum);
                            }
                            else
                            {
                                tapVis = saturate(gPrevDxrShadow.SampleLevel(sLinearClamp, tapPrevUv, 0.0f).r);
                            }
                            const float r2 = dot(vOff, vOff);
                            const float wTap = exp(-1.6f * r2) * (1.0f - smoothstep(wideDepthTol * 0.4f, wideDepthTol, tapDepthErr)) * saturate((tapNAlign - 0.62f) * 2.63f);
                            penSum += tapVis * wTap;
                            penWSum += wTap;
                        }
                        const float softVis = saturate(penSum / max(penWSum, 1e-4f));
                        dxrVis = lerp(dxrVis, softVis, smoothstep(0.35f, 1.6f, blurPx));
                    }
                }
            }
            const float motionPx = length(velPx);
            // Scale pixel motion thresholds by render width relative to 1080p so 4K camera turns
            // keep DXR shadow fusion active across the same angular velocity range as 1080p.
            const float resScale = max(float(uWidth) / 1920.0f, 1.0f);
            const float motionNormPx = motionPx / resScale;
            const float edgeMargin = min(min(prevUv.x, 1.0f - prevUv.x), min(prevUv.y, 1.0f - prevUv.y));
            const float borderFade = smoothstep(0.002f, 0.025f, edgeMargin);
            const float motionConf = hasPrevLinDepth
                ? (1.0f - smoothstep(260.0f, 560.0f, motionNormPx))
                : (1.0f - smoothstep(12.0f, 36.0f, motionNormPx));
            const float velDiffLo = hasPrevLinDepth
                ? (isRiggedAvatar ? max(12.0f * resScale, motionPx * 0.45f) : max(3.5f * resScale, motionPx * 0.14f))
                : 1.5f * resScale;
            const float velDiffHi = hasPrevLinDepth
                ? (isRiggedAvatar ? max(28.0f * resScale, motionPx * 0.85f) : max(10.0f * resScale, motionPx * 0.35f))
                : 4.5f * resScale;
            const float velEdgeStab = 1.0f - smoothstep(velDiffLo, velDiffHi, velDiffMax);
            const float silEdgeStab = hasPrevLinDepth
                ? (1.0f - smoothstep(18.0f, 64.0f, motionNormPx) * saturate(float(depthRejectedNbCount) * 0.08f))
                : (1.0f - smoothstep(1.5f, 6.0f, motionNormPx) * saturate(float(depthRejectedNbCount) * 0.25f));
            const float distFade = 1.0f - smoothstep(dxrMaxDist * 0.78f, dxrMaxDist, camDist);
            const float terminatorConf = isRiggedAvatar
                ? smoothstep(0.004f, 0.055f, NdotL)
                : smoothstep(0.02f, 0.14f, NdotL);
            // Wildfire R150 + R159c + R159f: With depth-validated 2x2 center reprojection (prevDepthReady),
            // never collapse dxrW on bumpy close-range surfaces just because bump-map neighbors disagree.
            const float dxrSpread = saturate(dxrMax - dxrMin);
            const float foliageSpeckleFloor = prevDepthReady ? 0.98f : 0.68f;
            const float foliageSpeckleStab = lerp(1.0f, foliageSpeckleFloor, smoothstep(0.45f, 0.95f, dxrSpread));
            const float thinIsoStab = prevDepthReady
                ? 1.0f
                : smoothstep(1.8f, 4.2f, dxrWSum);
            // Keep DXR shadow fusion strictly pure and monotonic (never splice current-frame CSM `vis`
            // onto 1-frame-lagged blurred `dxrVis` via any threshold or disagreement weight, which creates
            // a bright gap + razor-sharp 1px dark hairline aura on the leading edge of moving avatars).
            const float dxrW = saturate(distFade * borderFade * depthDisoccStab * motionConf * velEdgeStab * silEdgeStab * terminatorConf * foliageSpeckleStab * thinIsoStab * clamp(fd.rtxShadowParams.w, 0.0f, 1.0f));
            vis = lerp(vis, dxrVis, dxrW);
        }
    }

    const float farFade = smoothstep(maxShadowDist, maxShadowDist * 0.92f, camDist);
    gOutShadowMask[px] = saturate(lerp(1.0f, vis, farFade));
}
)";
    return kScreenSpaceSunShadowComputeHlsl;
}

const char* firedodoGetNativeSkinSeparableSssComputeHlsl() noexcept
{
    static const char* const kSkinSeparableSssComputeHlsl = R"(
cbuffer SkinSsssConsts : register(b0)
{
    row_major float4x4 uInvViewProj;
    uint  uWidth;
    uint  uHeight;
    uint  uFlags;        // bit 0: reverseZ, bit 1: reactiveAlphaMaskValid, bit 2: skinDirectSpecOverlayValid, bit 3: writeRrSssGuide
    float uSssStrength;  // clamped [0..1.5]
    float uProjScaleY;   // 1 / tan(fovY * 0.5)
    float uNearClip;
    float uFarClip;
    float uPad0;
};

Texture2D<float>    gDepth           : register(t0);
Texture2D<float4>   gThinGBuffer     : register(t1);
Texture2D<float4>   gPrimaryAlbedo   : register(t2);
Texture2D<float4>   gInHdr           : register(t3);
Texture2D<float>    gReactiveMask    : register(t4);
Texture2D<float3>   gSkinSpecOverlay : register(t5);
RWTexture2D<float4> gOutHdr          : register(u0);
RWTexture2D<float>  gOutRrSssGuide   : register(u1);

groupshared uint gTileHasSkin;

float3 ssssLoadDirectSpec(int2 p)
{
    const float3 s = gSkinSpecOverlay.Load(int3(p, 0));
    return all(isfinite(s)) ? max(s, float3(0.0f, 0.0f, 0.0f)) : float3(0.0f, 0.0f, 0.0f);
}

bool isSsssSkyDepth(float rawD)
{
    return ((uFlags & 1u) != 0u) ? (rawD <= 1e-6f) : (rawD >= 0.999995f);
}

// Strict avatar skin predicate:
//  - Blinn BoM skin: isRigged(4), !isPbr(2), !isCutout(8), skinMark(bits 6..7) == 1
//  - PBR BoM skin:   isRigged(4), isPbr(2), !isCutout(8), pbrSkinMark(16), metallic2Bit == 0, roughness > 0.18
bool isSsssSkinPixel(uint flags8, float roughness)
{
    if ((flags8 & 1u) == 0u)
    {
        return false;
    }
    const uint top2 = (flags8 >> 6u) & 3u;
    if ((flags8 & 14u) == 4u && top2 == 1u)
    {
        return true;
    }
    if ((flags8 & 30u) == 22u && top2 == 0u && roughness > 0.18f)
    {
        return true;
    }
    return false;
}

float3 ssssDecodeOctahedral(float2 enc)
{
    float2 f = enc * 2.0f - 1.0f;
    float3 n = float3(f.x, f.y, 1.0f - abs(f.x) - abs(f.y));
    const float t = saturate(-n.z);
    n.xy += float2(n.x >= 0.0f ? -t : t, n.y >= 0.0f ? -t : t);
    return normalize(n);
}

float ssssSrgbToLinCh(float c)
{
    const float x = saturate(c);
    return (x <= 0.04045f) ? (x * (1.0f / 12.92f)) : pow((x + 0.055f) * (1.0f / 1.055f), 2.4f);
}

float3 ssssSrgbToLin(float3 c)
{
    return float3(ssssSrgbToLinCh(c.r), ssssSrgbToLinCh(c.g), ssssSrgbToLinCh(c.b));
}

float ssssReconstructDist(float2 uv, float rawD)
{
    const float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    const float4 h = mul(uInvViewProj, float4(ndc, rawD, 1.0f));
    const float invW = (abs(h.w) > 1e-7f) ? (1.0f / h.w) : 1e7f;
    return length(h.xyz * invW);
}

// Jimenez 2015 / UE5 Burley-calibrated 7-tap separable human dermis kernel.
// Red diffuses widest (~2.2 mm dermal haemoglobin), green tight, blue near-sharp so shadows never bleach grey.
static const float  kSsssOffsets[7] = { -1.00f, -0.55f, -0.22f, 0.00f, +0.22f, +0.55f, +1.00f };
static const float3 kSsssWeights[7] = {
    float3(0.045f, 0.006f, 0.001f),
    float3(0.105f, 0.032f, 0.009f),
    float3(0.140f, 0.092f, 0.050f),
    float3(0.420f, 0.740f, 0.880f),
    float3(0.140f, 0.092f, 0.050f),
    float3(0.105f, 0.032f, 0.009f),
    float3(0.045f, 0.006f, 0.001f)
};

void runSkinSsssPass(uint3 dtid, uint groupIndex, float2 axisDir, bool isVertical)
{
    if (groupIndex == 0u)
    {
        gTileHasSkin = 0u;
    }
    GroupMemoryBarrierWithGroupSync();

    const bool inBounds = (dtid.x < uWidth) && (dtid.y < uHeight);
    const int2 px = int2(min(dtid.x, max(uWidth, 1u) - 1u), min(dtid.y, max(uHeight, 1u) - 1u));
    float rawD = 0.0f;
    float4 thin = float4(0.5f, 0.5f, 0.5f, 0.0f);
    float4 primAlb = float4(0.0f, 0.0f, 0.0f, 0.0f);
    bool isSkin = false;
    if (inBounds)
    {
        rawD = gDepth.Load(int3(px, 0));
        if (!isSsssSkyDepth(rawD))
        {
            thin = gThinGBuffer.Load(int3(px, 0));
            primAlb = gPrimaryAlbedo.Load(int3(px, 0));
            const uint flags8 = uint(primAlb.a * 255.0f + 0.5f);
            isSkin = isSsssSkinPixel(flags8, thin.b);
        }
    }
    if (isSkin)
    {
        InterlockedOr(gTileHasSkin, 1u);
    }
    GroupMemoryBarrierWithGroupSync();

    if (!inBounds)
    {
        return;
    }
    const bool writeRrSssGuide = isVertical && ((uFlags & 8u) != 0u);
    if (gTileHasSkin == 0u || !isSkin)
    {
        if (!isVertical)
        {
            gOutHdr[px] = gInHdr.Load(int3(px, 0));
        }
        else if (writeRrSssGuide)
        {
            gOutRrSssGuide[px] = 0.0f;
        }
        return;
    }

    const float4 centerHdr = gInHdr.Load(int3(px, 0));
    if (!all(isfinite(centerHdr.rgb)))
    {
        if (!isVertical) { gOutHdr[px] = centerHdr; }
        else if (writeRrSssGuide) { gOutRrSssGuide[px] = 0.0f; }
        return;
    }

    float alphaOverlayGuard = 1.0f;
    if ((uFlags & 2u) != 0u)
    {
        const float react = saturate(gReactiveMask.Load(int3(px, 0)));
        alphaOverlayGuard = 1.0f - smoothstep(0.04f, 0.25f, react);
    }

    const float2 invDims = 1.0f / float2(max(uWidth, 1u), max(uHeight, 1u));
    const float2 uv = (float2(px) + 0.5f) * invDims;
    const float centerDist = ssssReconstructDist(uv, rawD);
    const float distFade = 1.0f - smoothstep(6.0f, 10.5f, centerDist);
    const float pxPerMeter = (float(uHeight) * 0.5f * max(uProjScaleY, 0.5f)) / max(centerDist, 0.12f);
    const float maxStepPx = clamp(0.0022f * saturate(uSssStrength) * pxPerMeter, 0.0f, 9.0f);
    if (maxStepPx < 0.35f || distFade <= 1e-3f || alphaOverlayGuard <= 1e-3f)
    {
        if (!isVertical) { gOutHdr[px] = centerHdr; }
        else if (writeRrSssGuide) { gOutRrSssGuide[px] = 0.0f; }
        return;
    }

    const bool hasDirectSpec = ((uFlags & 4u) != 0u);
    const float3 centerN = ssssDecodeOctahedral(thin.xy);
    const float3 centerAlbLin = ssssSrgbToLin(primAlb.rgb);
    const float3 centerDemod = max(centerAlbLin, float3(0.06f, 0.06f, 0.06f));
    const float3 centerRgbRaw = max(centerHdr.rgb, float3(0.0f, 0.0f, 0.0f));
    // Skin Steg 4: Strip direct sun + raster lamp skin specular & peach fuzz in H-pass so dermal diffusion
    // blurs only underlying diffuse light; V-pass reads already-stripped scratch and adds center direct spec back.
    const float3 centerDirectSpec = (!isVertical && hasDirectSpec)
        ? (ssssLoadDirectSpec(px) * alphaOverlayGuard)
        : float3(0.0f, 0.0f, 0.0f);
    const float3 centerRgb = max(centerRgbRaw - min(centerDirectSpec, centerRgbRaw), float3(0.0f, 0.0f, 0.0f));
    const float3 centerIrr = centerRgb / centerDemod;
    const float centerIrrL = dot(centerIrr, float3(0.2126f, 0.7152f, 0.0722f));
    const float depthTol = max(0.012f, centerDist * 0.014f);
    const int2 maxPx = int2(int(uWidth) - 1, int(uHeight) - 1);

    float3 accumIrr = centerIrr * kSsssWeights[3];
    float3 accumW = kSsssWeights[3];
    [unroll]
    for (uint ti = 0u; ti < 7u; ++ti)
    {
        if (ti == 3u)
        {
            continue;
        }
        const int2 tapPx = clamp(px + int2(round(axisDir * (kSsssOffsets[ti] * maxStepPx))), int2(0, 0), maxPx);
        const float tapD = gDepth.Load(int3(tapPx, 0));
        if (isSsssSkyDepth(tapD))
        {
            continue;
        }
        const float4 tapThin = gThinGBuffer.Load(int3(tapPx, 0));
        const float4 tapAlb = gPrimaryAlbedo.Load(int3(tapPx, 0));
        const uint tapFlags8 = uint(tapAlb.a * 255.0f + 0.5f);
        if (!isSsssSkinPixel(tapFlags8, tapThin.b))
        {
            continue;
        }
        const float tapDist = ssssReconstructDist((float2(tapPx) + 0.5f) * invDims, tapD);
        const float depthErr = abs(tapDist - centerDist);
        if (depthErr > depthTol)
        {
            continue;
        }
        const float3 tapN = ssssDecodeOctahedral(tapThin.xy);
        const float nAlign = dot(tapN, centerN);
        if (nAlign < 0.45f)
        {
            continue;
        }
        float tapReactGuard = 1.0f;
        if ((uFlags & 2u) != 0u)
        {
            tapReactGuard = 1.0f - smoothstep(0.04f, 0.25f, saturate(gReactiveMask.Load(int3(tapPx, 0))));
            if (tapReactGuard <= 0.05f)
            {
                continue;
            }
        }
        const float3 rawTapHdr = max(gInHdr.Load(int3(tapPx, 0)).rgb, float3(0.0f, 0.0f, 0.0f));
        if (!all(isfinite(rawTapHdr)))
        {
            continue;
        }
        const float3 tapDirectSpec = (!isVertical && hasDirectSpec)
            ? (ssssLoadDirectSpec(tapPx) * tapReactGuard)
            : float3(0.0f, 0.0f, 0.0f);
        const float3 tapHdr = max(rawTapHdr - min(tapDirectSpec, rawTapHdr), float3(0.0f, 0.0f, 0.0f));
        const float3 tapDemod = max(ssssSrgbToLin(tapAlb.rgb), float3(0.06f, 0.06f, 0.06f));
        // Demodulate by albedo (keeping painted brows, freckles & eyeliner crisp), reject specular spikes,
        // and prevent bright lit areas from washing out or lifting deep umbra shadows.
        const float3 rawTapIrr = tapHdr / tapDemod;
        const float tapIrrL = dot(rawTapIrr, float3(0.2126f, 0.7152f, 0.0722f));
        const float maxTapL = min(max(centerIrrL * 1.85f + 0.04f, 0.06f), 2.0f);
        const float tapScale = (tapIrrL > maxTapL && tapIrrL > 1e-5f) ? (maxTapL / tapIrrL) : 1.0f;
        const float3 tapIrr = rawTapIrr * tapScale;
        const float bilatW = (1.0f - smoothstep(depthTol * 0.35f, depthTol, depthErr)) *
            saturate((nAlign - 0.45f) * (1.0f / 0.55f)) * tapReactGuard;
        const float3 w = kSsssWeights[ti] * bilatW;
        accumIrr += tapIrr * w;
        accumW += w;
    }

    const float3 filteredRgb = (accumIrr / max(accumW, float3(1e-4f, 1e-4f, 1e-4f))) * centerDemod;
    const float centerLuma = dot(centerRgb, float3(0.2126f, 0.7152f, 0.0722f));
    const float albLuma = max(dot(centerAlbLin, float3(0.2126f, 0.7152f, 0.0722f)), 0.06f);
    // Keep specPreserve for creator-authored gloss, ReSTIR DI lamp specular, and DXR reflections.
    const float specPreserve = smoothstep(1.35f, 3.2f, centerLuma / albLuma);
    const float effBlend = saturate(uSssStrength) * distFade * alphaOverlayGuard * (1.0f - specPreserve * 0.75f);
    float3 finalOutRgb = max(lerp(centerRgb, filteredRgb, effBlend), float3(0.0f, 0.0f, 0.0f));
    if (isVertical && (hasDirectSpec || writeRrSssGuide))
    {
        const float3 origPreSssRaw = gOutHdr[px].rgb;
        const bool origFinite = all(isfinite(origPreSssRaw));
        const float3 origPreSssHdr = origFinite ? max(origPreSssRaw, float3(0.0f, 0.0f, 0.0f)) : float3(0.0f, 0.0f, 0.0f);
        if (hasDirectSpec)
        {
            const float3 addDirectSpec = ssssLoadDirectSpec(px) * alphaOverlayGuard;
            finalOutRgb += origFinite ? min(addDirectSpec, origPreSssHdr) : addDirectSpec;
        }
        if (writeRrSssGuide)
        {
            // NVIDIA DLSS-RR Guide 4.1.12 (kBufferTypeScreenSpaceSubsurfaceScatteringGuide = 58):
            // signed 1-channel FP16 lum(colorAfterSSS - colorBeforeSSS) with lum(s) = (r + 2g + b) / 4.
            const float3 sssDiff = finalOutRgb - origPreSssHdr;
            const float sssGuideLum = (origFinite && all(isfinite(sssDiff)))
                ? clamp((sssDiff.r + 2.0f * sssDiff.g + sssDiff.b) * 0.25f, -65000.0f, 65000.0f)
                : 0.0f;
            gOutRrSssGuide[px] = sssGuideLum;
        }
    }
    gOutHdr[px] = float4(finalOutRgb, centerHdr.a);
}

[numthreads(8, 8, 1)]
void CSSkinSeparableSssH(uint3 dtid : SV_DispatchThreadID, uint groupIndex : SV_GroupIndex)
{
    runSkinSsssPass(dtid, groupIndex, float2(1.0f, 0.0f), false);
}

[numthreads(8, 8, 1)]
void CSSkinSeparableSssV(uint3 dtid : SV_DispatchThreadID, uint groupIndex : SV_GroupIndex)
{
    runSkinSsssPass(dtid, groupIndex, float2(0.0f, 1.0f), true);
}
)";
    return kSkinSeparableSssComputeHlsl;
}
