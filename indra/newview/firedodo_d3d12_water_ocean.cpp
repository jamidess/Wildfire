// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_water_ocean.cpp
 * @brief Native D3D12 3-Cascade JONSWAP/TMA GPU Compute FFT Ocean (SRV 8192u) +
 *        512x512 RG16_FLOAT Persistent World-Anchored Ping-Pong Foam Sim (SRV 8193u).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_water_ocean.h"
#include "firedodo_d3d12_core_shared_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace firedodo_d3d12_cutover
{
    const char* firedodoGetNativeWaterOceanFftHlsl() noexcept
    {
        static const std::string kOceanFftHlsl = std::string(R"(
// ============================================================================
// Firedodo Native D3D12 — 3-Cascade 256x256 JONSWAP/TMA (Horvath 2015) FFT Ocean
// Pack: 2 real fields per complex FFT -> 4 complex channels in 2 RGBA16F textures:
//   SpecA.xy = Dz + i*Dx,  SpecA.zw = Dy + i*Sx
//   SpecB.xy = Sy + i*Jxx, SpecB.zw = Jyy + i*Jxy
// Final 6-slice 5-mip Atlas (SRV 8192u):
//   Slices 0..2: (dispX, dispY, dispZ, lambdaMin)
//   Slices 3..5: (slopeX, slopeY, jXX+jYY, detJ)
// ============================================================================

cbuffer OceanFftConstants : register(b0)
{
    float4 uCascadePatchSizes;     // x=L0(184), y=L1(47), z=L2(11), w=oceanDepthM(24)
    float4 uCascadeKMin;           // x=kMin0, y=kMin1, z=kMin2, w=waveStrength
    float4 uCascadeKMax;           // x=kMax0, y=kMax1, z=kMax2, w=phaseTimeSec
    float4 uWindAndDirs;           // xy=domDir1, z=windSpeedMs, w=scaleMod
    float4 uCrossSwellAndSpread;   // xy=domDir2, z=crossSwell, w=spreadExp
    float4 uSpectralWeights;       // x=longW, y=midW, z=chopW, w=steepMul
    float4 uChoppinessScales;      // x=chop0, y=chop1, z=chop2, w=geoWaveScale
    float4 uFoamOriginAndDelta;    // xy=curOrigin, zw=reprojDeltaUv
    float4 uFoamSpanAndDt;         // x=spanM, y=dtSec, z=seaState, w=shoreFoamStr
    float4 uFoamWindAndWaterZ;     // xy=windVelXY, z=waterZ, w=invTerrainSizeM
    float4 uFoamTerrainAndFlags;   // xy=terrainOrigin, z=resetFlag, w=gustTimeSec
};

cbuffer OceanPassConstants : register(b1)
{
    uint4 uPassParams; // x=dstMip, y=dstDim, z=sliceCount, w=pad
};

Texture2DArray<float4>   tInA       : register(t0);
Texture2DArray<float4>   tInB       : register(t1);
RWTexture2DArray<float4> uOutA      : register(u0);
RWTexture2DArray<float4> uOutB      : register(u1);

static const float kPi = 3.14159265359f;
static const float kTwoPi = 6.28318530718f;
static const float kGravity = 9.81f;
static const float kCapillaryKmSq = 136900.0f; // 370^2 rad^2/m^2

float oceanHash01(uint3 p)
{
    uint h = p.x * 374761393u + p.y * 668265263u + p.z * 1442695041u + 2654435761u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    h = h ^ (h >> 16u);
    return float(h & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

float2 oceanBoxMuller(int mx, int my, uint cascade)
{
    uint ux = uint(mx & 255);
    uint uy = uint(my & 255);
    float u1 = max(oceanHash01(uint3(ux, uy, cascade * 2u + 1u)), 1e-6f);
    float u2 = oceanHash01(uint3(ux, uy, cascade * 2u + 2u));
    float mag = sqrt(-2.0f * log(u1));
    float sA, cA;
    sincos(kTwoPi * u2, sA, cA);
    return float2(mag * cA, mag * sA);
}

float oceanDispersion(float k, float depthM, out float outDOmegaDk)
{
    float kh = min(k * depthM, 20.0f);
    float th = tanh(kh);
    float cap = 1.0f + (k * k) / kCapillaryKmSq;
    float omega = sqrt(max(kGravity * k * th * cap, 1e-8f));
    float sech2 = max(1.0f - th * th, 0.0f);
    float dGrav = kGravity * (th + kh * sech2) * cap;
    float dCap = kGravity * k * th * ((2.0f * k) / kCapillaryKmSq);
    outDOmegaDk = 0.5f * (dGrav + dCap) / max(omega, 1e-5f);
    return omega;
}

float2 evalJonswapTmaH0(int mx, int my, uint cascade)
{
    if ((mx == 0 && my == 0) || mx == -128 || my == -128)
    {
        return float2(0.0f, 0.0f);
    }

    float L = (cascade == 0u) ? uCascadePatchSizes.x : ((cascade == 1u) ? uCascadePatchSizes.y : uCascadePatchSizes.z);
    float kMin = (cascade == 0u) ? uCascadeKMin.x : ((cascade == 1u) ? uCascadeKMin.y : uCascadeKMin.z);
    float kMax = (cascade == 0u) ? uCascadeKMax.x : ((cascade == 1u) ? uCascadeKMax.y : uCascadeKMax.z);
    float bandW = (cascade == 0u) ? uSpectralWeights.x : ((cascade == 1u) ? uSpectralWeights.y : uSpectralWeights.z);
    if (L <= 1e-3f || bandW <= 1e-4f || uCascadeKMin.w <= 1e-4f)
    {
        return float2(0.0f, 0.0f);
    }

    float dk = kTwoPi / L;
    float2 kVec = float2(float(mx), float(my)) * dk;
    float k = length(kVec);
    if (k < 1e-5f)
    {
        return float2(0.0f, 0.0f);
    }

    // Smooth non-overlapping band partition across the 3 cascades
    float loGate = (cascade == 0u) ? 1.0f : smoothstep(kMin * 0.88f, kMin * 1.18f, k);
    float hiGate = (cascade == 2u) ? 1.0f : (1.0f - smoothstep(kMax * 0.84f, kMax * 1.14f, k));
    float bandGate = loGate * hiGate;
    if (bandGate <= 1e-5f)
    {
        return float2(0.0f, 0.0f);
    }

    float depthM = max(uCascadePatchSizes.w, 4.0f);
    float dOmegaDk = 0.0f;
    float omega = oceanDispersion(k, depthM, dOmegaDk);

    // Horvath (2015) Empirical JONSWAP + TMA finite-depth spectrum
    float U10 = clamp(uWindAndDirs.z, 2.2f, 26.0f);
    float fetchM = lerp(18000.0f, 135000.0f, saturate((U10 - 2.0f) / 18.0f));
    float alphaJ = 0.076f * pow(max((U10 * U10) / (fetchM * kGravity), 1e-6f), 0.22f);
    float omegaP = 22.0f * pow((kGravity * kGravity) / max(U10 * fetchM, 1.0f), 1.0f / 3.0f);
    float sigma = (omega <= omegaP) ? 0.07f : 0.09f;
    float peakRatio = (omega - omegaP) / max(sigma * omegaP, 1e-4f);
    float gammaFactor = pow(3.3f, exp(-0.5f * peakRatio * peakRatio));
    float invOmega = 1.0f / max(omega, 0.08f);
    float invOmega5 = invOmega * invOmega * invOmega * invOmega * invOmega;
    float pRatio4 = pow(omegaP * invOmega, 4.0f);
    float sJonswap = alphaJ * (kGravity * kGravity) * invOmega5 * exp(-1.25f * min(pRatio4, 60.0f)) * gammaFactor;

    float omegaH = omega * sqrt(depthM / kGravity);
    float phiTma = (omegaH <= 1.0f)
        ? (0.5f * omegaH * omegaH)
        : ((omegaH < 2.0f) ? (1.0f - 0.5f * (2.0f - omegaH) * (2.0f - omegaH)) : 1.0f);

    // Directional spreading (primary wind/EEP + secondary cross-swell + mild natural opposing energy)
    float2 kDir = kVec / k;
    float2 domDir1 = normalize(uWindAndDirs.xy + float2(1e-6f, 0.0f));
    float2 domDir2 = normalize(uCrossSwellAndSpread.xy + float2(1e-6f, 0.0f));
    float spreadExp = clamp(uCrossSwellAndSpread.w * 0.65f, 1.5f, 9.5f);
    float cosHalf1 = saturate(dot(kDir, domDir1) * 0.5f + 0.5f);
    float dirPrimary = pow(cosHalf1, spreadExp) * (0.22f + 0.16f * spreadExp);
    float dirEnergy = lerp(0.16f, dirPrimary, 0.88f);
    float crossW = saturate(uCrossSwellAndSpread.z);
    if (crossW > 1e-3f)
    {
        float cosHalf2 = saturate(dot(kDir, domDir2) * 0.5f + 0.5f);
        float dirCross = pow(cosHalf2, max(spreadExp * 0.80f, 1.5f)) * (0.22f + 0.14f * spreadExp);
        dirEnergy = lerp(dirEnergy, max(dirEnergy, dirCross), crossW * 0.68f);
    }

    // Gentle capillary floor in Cascade 2 so calm/moderate seas keep natural micro-shimmer
    float capBoost = (cascade == 2u) ? (1.0f + 0.45f * smoothstep(2.0f, 18.0f, k)) : 1.0f;
    float shortDamp = exp(-k * k * 0.00022f);
    float eK = sJonswap * phiTma * dirEnergy * (dOmegaDk / k) * shortDamp * bandGate * capBoost;

    // Controlled amplitude scaling coupled to Firedodo weather/EEP waveStrength and user band weights
    float energyGain = clamp(uCascadeKMin.w, 0.0f, 1.5f) * clamp(uWindAndDirs.w, 0.65f, 1.45f);
    float cascNorm = (cascade == 0u) ? 0.48f : ((cascade == 1u) ? 0.58f : 0.68f);
    float specAmp = sqrt(max(2.0f * eK * dk * dk, 0.0f)) * bandW * energyGain * cascNorm;
    specAmp = min(specAmp, 0.45f);

    float2 gauss = oceanBoxMuller(mx, my, cascade);
    return gauss * (specAmp * 0.70710678f);
}

[numthreads(8, 8, 1)]
void CSOceanInitSpectrum(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= 256u || dtid.y >= 256u || dtid.z >= 3u)
    {
        return;
    }
    int mx = (dtid.x < 128u) ? int(dtid.x) : (int(dtid.x) - 256);
    int my = (dtid.y < 128u) ? int(dtid.y) : (int(dtid.y) - 256);
    float2 h0Pos = evalJonswapTmaH0(mx, my, dtid.z);
    float2 h0Neg = evalJonswapTmaH0(-mx, -my, dtid.z);
    // Store h0(k) in .xy and conj(h0(-k)) in .zw for single-read Hermitian evolution
    uOutA[dtid] = float4(h0Pos.x, h0Pos.y, h0Neg.x, -h0Neg.y);
}
)") + std::string(R"(
[numthreads(8, 8, 1)]
void CSOceanTimeSpectrum(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= 256u || dtid.y >= 256u || dtid.z >= 3u)
    {
        return;
    }
    int mx = (dtid.x < 128u) ? int(dtid.x) : (int(dtid.x) - 256);
    int my = (dtid.y < 128u) ? int(dtid.y) : (int(dtid.y) - 256);
    uint cascade = dtid.z;
    float L = (cascade == 0u) ? uCascadePatchSizes.x : ((cascade == 1u) ? uCascadePatchSizes.y : uCascadePatchSizes.z);
    float dk = kTwoPi / max(L, 1.0f);
    float2 kVec = float2(float(mx), float(my)) * dk;
    float k = length(kVec);

    float4 h0Pack = tInA.Load(int4(dtid.x, dtid.y, cascade, 0));
    if (k < 1e-5f)
    {
        uOutA[dtid] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        uOutB[dtid] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    float unusedD;
    float omega = oceanDispersion(k, max(uCascadePatchSizes.w, 4.0f), unusedD);
    float phase = omega * uCascadeKMax.w;
    float sT, cT;
    sincos(phase, sT, cT);

    // h(k, t) = 0.7071 * (h0(k) * e^{-i*omega*t} + conj(h0(-k)) * e^{+i*omega*t})
    // (Using e^{-i*omega*t} makes waves propagate forward in +domDir1!)
    float2 hPos = float2(h0Pack.x * cT + h0Pack.y * sT, -h0Pack.x * sT + h0Pack.y * cT);
    float2 hNeg = float2(h0Pack.z * cT - h0Pack.w * sT,  h0Pack.z * sT + h0Pack.w * cT);
    float2 h = (hPos + hNeg) * 0.70710678f;

    float invK = rcp(k);
    float2 kDir = kVec * invK;

    // All 8 spectra are Hermitian-symmetric -> purely real spatial fields:
    //   Dz  = h
    //   Dx  = +i * kDir.x * h   (pinches inward toward crests -> sharp trochoidal peaks!)
    //   Dy  = +i * kDir.y * h
    //   Sx  = +i * kVec.x * h   (exact dDz/dx)
    //   Sy  = +i * kVec.y * h   (exact dDz/dy)
    //   Jxx = -(kVec.x * kDir.x) * h   (exact dDx/dx <= 0 at crest!)
    //   Jyy = -(kVec.y * kDir.y) * h   (exact dDy/dy <= 0 at crest!)
    //   Jxy = -(kVec.x * kDir.y) * h   (exact dDx/dy)
    float2 iH = float2(-h.y, h.x);
    float2 Dz  = h;
    float2 Dx  = iH * kDir.x;
    float2 Dy  = iH * kDir.y;
    float2 Sx  = iH * kVec.x;
    float2 Sy  = iH * kVec.y;
    float2 Jxx = h * (-kVec.x * kDir.x);
    float2 Jyy = h * (-kVec.y * kDir.y);
    float2 Jxy = h * (-kVec.x * kDir.y);

    // 2-for-1 real packing: A + i*B = (A.x - B.y, A.y + B.x)
    float2 pDzDx   = float2(Dz.x  - Dx.y,  Dz.y  + Dx.x);
    float2 pDySx   = float2(Dy.x  - Sx.y,  Dy.y  + Sx.x);
    float2 pSyJxx  = float2(Sy.x  - Jxx.y, Sy.y  + Jxx.x);
    float2 pJyyJxy = float2(Jyy.x - Jxy.y, Jyy.y + Jxy.x);

    uOutA[dtid] = float4(pDzDx, pDySx);
    uOutB[dtid] = float4(pSyJxx, pJyyJxy);
}

groupshared float4 gsFftA[256];
groupshared float4 gsFftB[256];

void runSharedRadix2Ifft256(uint tid)
{
    [unroll]
    for (uint stage = 0u; stage < 8u; ++stage)
    {
        uint halfSize = 1u << stage;
        uint size = halfSize << 1u;
        uint block = tid >> (stage + 1u);
        uint j = tid & (size - 1u);
        bool isUpper = (j < halfSize);
        uint k = isUpper ? j : (j - halfSize);
        uint i0 = (block << (stage + 1u)) + k;
        uint i1 = i0 + halfSize;

        float ang = (kTwoPi * float(k)) / float(size);
        float sW, cW;
        sincos(ang, sW, cW);

        float4 a0 = gsFftA[i0];
        float4 a1 = gsFftA[i1];
        float4 b0 = gsFftB[i0];
        float4 b1 = gsFftB[i1];
        GroupMemoryBarrierWithGroupSync();

        float2 wa0 = float2(cW * a1.x - sW * a1.y, sW * a1.x + cW * a1.y);
        float2 wa1 = float2(cW * a1.z - sW * a1.w, sW * a1.z + cW * a1.w);
        float2 wb0 = float2(cW * b1.x - sW * b1.y, sW * b1.x + cW * b1.y);
        float2 wb1 = float2(cW * b1.z - sW * b1.w, sW * b1.z + cW * b1.w);

        float sgn = isUpper ? 1.0f : -1.0f;
        gsFftA[tid] = float4(a0.xy + sgn * wa0, a0.zw + sgn * wa1);
        gsFftB[tid] = float4(b0.xy + sgn * wb0, b0.zw + sgn * wb1);
        GroupMemoryBarrierWithGroupSync();
    }
}

[numthreads(256, 1, 1)]
void CSOceanFftHorizontal(uint3 gtid : SV_GroupThreadID, uint3 gid : SV_GroupID)
{
    uint tid = gtid.x;
    uint y = gid.y;
    uint slice = gid.z;
    uint rev = reversebits(tid) >> 24u;

    gsFftA[tid] = tInA.Load(int4(rev, y, slice, 0));
    gsFftB[tid] = tInB.Load(int4(rev, y, slice, 0));
    GroupMemoryBarrierWithGroupSync();

    runSharedRadix2Ifft256(tid);

    uOutA[uint3(tid, y, slice)] = gsFftA[tid];
    uOutB[uint3(tid, y, slice)] = gsFftB[tid];
}

[numthreads(256, 1, 1)]
void CSOceanFftVerticalAssemble(uint3 gtid : SV_GroupThreadID, uint3 gid : SV_GroupID)
{
    uint tid = gtid.x;
    uint x = gid.x;
    uint slice = gid.z;
    uint rev = reversebits(tid) >> 24u;

    gsFftA[tid] = tInA.Load(int4(x, rev, slice, 0));
    gsFftB[tid] = tInB.Load(int4(x, rev, slice, 0));
    GroupMemoryBarrierWithGroupSync();

    runSharedRadix2Ifft256(tid);

    float4 valA = gsFftA[tid];
    float4 valB = gsFftB[tid];
    float chop = (slice == 0u) ? uChoppinessScales.x : ((slice == 1u) ? uChoppinessScales.y : uChoppinessScales.z);

    float dz  = clamp(valA.x, -4.0f, 4.0f);
    float dx  = clamp(valA.y * chop, -3.0f, 3.0f);
    float dy  = clamp(valA.z * chop, -3.0f, 3.0f);
    float sxRaw = clamp(valA.w, -4.0f, 4.0f);
    float syRaw = clamp(valB.x, -4.0f, 4.0f);
    float jxx = clamp(valB.y * chop, -2.5f, 2.5f);
    float jyy = clamp(valB.z * chop, -2.5f, 2.5f);
    float jxy = clamp(valB.w * chop, -2.0f, 2.0f);

    float jTr = 0.5f * ((1.0f + jxx) + (1.0f + jyy));
    float jDf = 0.5f * ((1.0f + jxx) - (1.0f + jyy));
    float lambdaMin = jTr - sqrt(jDf * jDf + jxy * jxy);
    float detJ = (1.0f + jxx) * (1.0f + jyy) - jxy * jxy;

    // Exact Gerstner-sharpened slope (crest horizontal compression naturally steepens the wave peak!)
    float denom = max(1.0f + 0.45f * (jxx + jyy), 0.38f);
    float sx = clamp(sxRaw / denom, -3.0f, 3.0f);
    float sy = clamp(syRaw / denom, -3.0f, 3.0f);

    uOutA[uint3(x, tid, slice)]      = float4(dx, dy, dz, lambdaMin);
    uOutA[uint3(x, tid, slice + 3u)] = float4(sx, sy, jxx + jyy, detJ);
}

[numthreads(8, 8, 1)]
void CSOceanMipDownsample(uint3 dtid : SV_DispatchThreadID)
{
    uint dstDim = uPassParams.y;
    if (dtid.x >= dstDim || dtid.y >= dstDim || dtid.z >= 6u)
    {
        return;
    }
    uint srcDim = dstDim << 1u;
    uint sx0 = dtid.x << 1u;
    uint sy0 = dtid.y << 1u;
    uint sx1 = (sx0 + 1u) & (srcDim - 1u);
    uint sy1 = (sy0 + 1u) & (srcDim - 1u);

    float4 c00 = tInA.Load(int4(sx0, sy0, dtid.z, 0));
    float4 c10 = tInA.Load(int4(sx1, sy0, dtid.z, 0));
    float4 c01 = tInA.Load(int4(sx0, sy1, dtid.z, 0));
    float4 c11 = tInA.Load(int4(sx1, sy1, dtid.z, 0));
    uOutA[dtid] = (c00 + c10 + c01 + c11) * 0.25f;
}
)");
        return kOceanFftHlsl.c_str();
    }

    const char* firedodoGetNativeWaterFoamSimHlsl() noexcept
    {
        static const std::string kOceanFoamSimHlsl = std::string(R"(
// ============================================================================
// Firedodo Native D3D12 — 512x512 Persistent World-Anchored Ping-Pong Foam Sim
// Output RG16F (SRV 8193u):
//   .r = fresh breaking whitecap core (tau ~ 3.5..5.5s, feeds into .g as it collapses)
//   .g = persistent wind-advected lacy foam trail & subsurface aerated bubble veil (tau ~ 13..22s)
// ============================================================================

cbuffer OceanFftConstants : register(b0)
{
    float4 uCascadePatchSizes;     // x=L0(184), y=L1(47), z=L2(11), w=oceanDepthM(24)
    float4 uCascadeKMin;           // x=kMin0, y=kMin1, z=kMin2, w=waveStrength
    float4 uCascadeKMax;           // x=kMax0, y=kMax1, z=kMax2, w=phaseTimeSec
    float4 uWindAndDirs;           // xy=domDir1, z=windSpeedMs, w=scaleMod
    float4 uCrossSwellAndSpread;   // xy=domDir2, z=crossSwell, w=spreadExp
    float4 uSpectralWeights;       // x=longW, y=midW, z=chopW, w=steepMul
    float4 uChoppinessScales;      // x=chop0, y=chop1, z=chop2, w=geoWaveScale
    float4 uFoamOriginAndDelta;    // xy=curOrigin, zw=reprojDeltaUv
    float4 uFoamSpanAndDt;         // x=spanM, y=dtSec, z=seaState, w=shoreFoamStr
    float4 uFoamWindAndWaterZ;     // xy=windVelXY, z=waterZ, w=invTerrainSizeM
    float4 uFoamTerrainAndFlags;   // xy=terrainOrigin, z=resetFlag, w=gustTimeSec
};

Texture2D<float2>      tPrevFoam      : register(t0);
Texture2DArray<float4> tOceanAtlas    : register(t1);
Texture2D<float>       tTerrainHeight : register(t2);
RWTexture2D<float2>    uCurrFoam      : register(u0);

SamplerState sLinearWrap  : register(s0);
SamplerState sLinearClamp : register(s1);

float foamHash21(float2 p)
{
    float2 q = frac(p * float2(0.1031f, 0.1030f));
    q += dot(q, q.yx + 33.33f);
    return frac((q.x + q.y) * q.x);
}

float foamValueNoise(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    float2 u = f * f * (3.0f - 2.0f * f);
    float a = foamHash21(i);
    float b = foamHash21(i + float2(1.0f, 0.0f));
    float c = foamHash21(i + float2(0.0f, 1.0f));
    float d = foamHash21(i + float2(1.0f, 1.0f));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float2 sampleTotalDispXY(float2 worldXY)
{
    float2 uv0 = worldXY / max(uCascadePatchSizes.x, 1.0f);
    float2 uv1 = worldXY / max(uCascadePatchSizes.y, 1.0f);
    float2 uv2 = worldXY / max(uCascadePatchSizes.z, 1.0f);
    float2 d0 = tOceanAtlas.SampleLevel(sLinearWrap, float3(uv0, 0.0f), 0.0f).xy;
    float2 d1 = tOceanAtlas.SampleLevel(sLinearWrap, float3(uv1, 1.0f), 0.0f).xy;
    float2 d2 = tOceanAtlas.SampleLevel(sLinearWrap, float3(uv2, 2.0f), 0.0f).xy;
    return (d0 + d1 + d2) * clamp(uChoppinessScales.w, 0.25f, 1.5f);
}

[numthreads(8, 8, 1)]
void CSOceanFoamSim(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= 512u || dtid.y >= 512u)
    {
        return;
    }

    const float spanM = max(uFoamSpanAndDt.x, 16.0f);
    const float invSpanM = rcp(spanM);
    const float dt = clamp(uFoamSpanAndDt.y, 0.0f, 0.066f);
    const float seaState = saturate(uFoamSpanAndDt.z);
    const float shoreFoamStr = clamp(uFoamSpanAndDt.w, 0.0f, 1.5f);
    const float2 uv = (float2(dtid.xy) + 0.5f) * (1.0f / 512.0f);
    const float2 worldXY = uFoamOriginAndDelta.xy + (uv - 0.5f) * spanM;

    // 1. Sample FFT displacement & slope for Lagrangian crest alignment + orbital/wind advection
    float2 roughDisp = sampleTotalDispXY(worldXY);
    float2 restXY = worldXY - roughDisp * 0.72f;
    float2 uv0 = restXY / max(uCascadePatchSizes.x, 1.0f);
    float2 uv1 = restXY / max(uCascadePatchSizes.y, 1.0f);
    float2 uv2 = restXY / max(uCascadePatchSizes.z, 1.0f);

    float4 d0 = tOceanAtlas.SampleLevel(sLinearWrap, float3(uv0, 0.0f), 0.0f);
    float4 d1 = tOceanAtlas.SampleLevel(sLinearWrap, float3(uv1, 1.0f), 0.0f);
    float4 d2 = tOceanAtlas.SampleLevel(sLinearWrap, float3(uv2, 2.0f), 0.0f);
    float4 s0 = tOceanAtlas.SampleLevel(sLinearWrap, float3(uv0, 3.0f), 0.0f);
    float4 s1 = tOceanAtlas.SampleLevel(sLinearWrap, float3(uv1, 4.0f), 0.0f);
    float4 s2 = tOceanAtlas.SampleLevel(sLinearWrap, float3(uv2, 5.0f), 0.0f);

    // 2. Semi-Lagrangian temporal advection + differential decay (R = core, G = lingering windrow trail)
    float coreFoam = 0.0f;
    float trailFoam = 0.0f;
    const bool resetHist = (uFoamTerrainAndFlags.z > 0.5f);
    if (!resetHist)
    {
        float2 windVel = uFoamWindAndWaterZ.xy;
        float windSpd = length(windVel);
        float2 windDir = (windSpd > 0.05f) ? (windVel / windSpd) : normalize(uWindAndDirs.xy + float2(1e-5f, 0.0f));
        float2 perpWind = float2(-windDir.y, windDir.x);

        // Gentle Langmuir cross-wind shear so foam trails naturally organize into elongated windrows
        float crossBand = sin(dot(worldXY, perpWind) * 0.42f + foamValueNoise(worldXY * 0.06f) * 3.5f);
        float2 driftVel = windVel * 0.055f + windDir * (0.14f + 0.16f * seaState)
                        + perpWind * (crossBand * 0.12f * (0.3f + 0.7f * seaState))
                        + (s0.xy * 0.18f + s1.xy * 0.12f);
        float2 prevUv = uv + uFoamOriginAndDelta.zw - driftVel * (dt * invSpanM);

        float edgeFade = smoothstep(0.004f, 0.045f, prevUv.x) * smoothstep(0.004f, 0.045f, prevUv.y)
                       * smoothstep(0.004f, 0.045f, 1.0f - prevUv.x) * smoothstep(0.004f, 0.045f, 1.0f - prevUv.y);
        if (edgeFade > 1e-4f)
        {
            float2 prevC = tPrevFoam.SampleLevel(sLinearClamp, prevUv, 0.0f);
            // Soft anisotropic diffusion along trail channel (.g) so lace widens organically over time
            float2 texel = float2(1.0f / 512.0f, 1.0f / 512.0f);
            float2 advOff = windDir * (texel * 1.15f);
            float2 latOff = perpWind * (texel * 0.65f);
            float gBlur = prevC.g * 0.44f
                        + (tPrevFoam.SampleLevel(sLinearClamp, prevUv + advOff, 0.0f).g
                         + tPrevFoam.SampleLevel(sLinearClamp, prevUv - advOff, 0.0f).g) * 0.18f
                        + (tPrevFoam.SampleLevel(sLinearClamp, prevUv + latOff, 0.0f).g
                         + tPrevFoam.SampleLevel(sLinearClamp, prevUv - latOff, 0.0f).g) * 0.10f;

            if (dt > 1e-5f)
            {
                float coreTau = lerp(3.4f, 5.4f, seaState);
                float trailTau = lerp(12.5f, 21.0f, seaState);
                float coreDecay = exp(-dt / coreTau);
                float trailDecay = exp(-dt / trailTau);
                float collapsedCore = prevC.r * (1.0f - coreDecay);
                coreFoam = prevC.r * coreDecay * edgeFade;
                // Collapsing dense whitecap feeds directly into persistent lacy trail & subsurface bubbles!
                trailFoam = (gBlur * trailDecay + collapsedCore * 1.15f) * edgeFade;
            }
            else
            {
                // Photo-mode time freeze: preserve exact foam without decay!
                coreFoam = prevC.r * edgeFade;
                trailFoam = prevC.g * edgeFade;
            }
        }
    }

    // 3. Terrain shallow-water check (for open-water wave damping AND shoreline surf injection)
    float waterDepthM = 20.0f;
    bool hasTerrain = false;
    if (uFoamWindAndWaterZ.w > 1e-6f)
    {
        float2 tUv = (worldXY - uFoamTerrainAndFlags.xy) * uFoamWindAndWaterZ.w;
        if (tUv.x >= 0.002f && tUv.x <= 0.998f && tUv.y >= 0.002f && tUv.y <= 0.998f)
        {
            float landZ = tTerrainHeight.SampleLevel(sLinearClamp, tUv, 0.0f);
            waterDepthM = uFoamWindAndWaterZ.z - landZ;
            hasTerrain = true;
        }
    }
    float deepMask = hasTerrain ? smoothstep(0.35f, 1.85f, waterDepthM) : 1.0f;

    // 4. Multi-Cascade Jacobian Breaking Crest Injection (small chop riding on big swell breaks realistically!)
    float whitecapGain = saturate(shoreFoamStr) * smoothstep(0.04f, 0.88f, seaState);
    if (whitecapGain > 1e-3f && deepMask > 1e-3f)
    {
        float dispZ = d0.z + d1.z + d2.z;
        float slopeMag = length(s0.xy + s1.xy + s2.xy * 0.65f);

        // Combine minor-eigenvalue compression (1 - lambdaMin) AND determinant folding (1 - detJ) across cascades
        float c0 = max(0.0f, 1.0f - d0.w) * 0.88f + max(0.0f, 1.0f - s0.w) * 0.28f;
        float c1 = max(0.0f, 1.0f - d1.w) * 1.32f + max(0.0f, 1.0f - s1.w) * 0.42f;
        float c2 = max(0.0f, 1.0f - d2.w) * 0.92f + max(0.0f, 1.0f - s2.w) * 0.30f;
        float combinedFold = c0 + c1 + c2;

        // Crest elevation + steepness gate ensures foam spawns strictly on steep upper wave crests, never troughs
        float crestGate = smoothstep(-0.02f, 0.22f, dispZ) * smoothstep(0.12f, 0.56f, slopeMag);

        // Organic drifting gust/group breakup so whitecaps form broken crescent arcs instead of uniform bands
        float2 gustUv = restXY * 0.028f - uWindAndDirs.xy * (uFoamTerrainAndFlags.w * 0.014f);
        float gustN = foamValueNoise(gustUv) * 0.65f + foamValueNoise(gustUv * 2.3f + float2(7.1f, 3.4f)) * 0.35f;
        float gustMod = 0.58f + 0.82f * gustN;

        float breakThresh = lerp(0.84f, 0.36f, seaState);
        float breakEnergy = smoothstep(breakThresh, breakThresh + 0.56f, combinedFold * gustMod)
                          * crestGate * whitecapGain * deepMask;

        if (breakEnergy > 1e-4f)
        {
            float injectRate = (dt > 1e-5f) ? saturate(dt * 9.0f) : 1.0f;
            coreFoam = max(coreFoam, lerp(coreFoam, saturate(breakEnergy * 1.38f), injectRate));
            trailFoam = max(trailFoam, saturate(breakEnergy * 0.92f));
        }
    }

    // 5. Shoreline Surf & Swash Backwash Injection
    if (hasTerrain && shoreFoamStr > 1e-3f && waterDepthM > -0.18f && waterDepthM < 1.95f)
    {
        float swashPhase = uCascadeKMax.w * 1.65f + foamValueNoise(worldXY * 0.14f) * 3.8f;
        float swashWave = 0.5f + 0.5f * sin(waterDepthM * 8.5f - swashPhase);
        float surfZone = smoothstep(1.85f, 0.15f, waterDepthM) * smoothstep(-0.14f, 0.04f, waterDepthM);
        float shoreCrest = saturate((d1.z + d2.z) * 2.2f + 0.45f);
        float shoreEnergy = surfZone * (0.42f + 0.58f * swashWave * shoreCrest) * saturate(shoreFoamStr) * (0.58f + 0.42f * seaState);

        coreFoam = max(coreFoam, shoreEnergy * 0.95f);
        trailFoam = max(trailFoam, shoreEnergy * 0.85f);
    }

    uCurrFoam[dtid.xy] = float2(clamp(coreFoam, 0.0f, 1.4f), clamp(trailFoam, 0.0f, 1.4f));
}
)");
        return kOceanFoamSimHlsl.c_str();
    }

    namespace
    {
        constexpr U32 kFftDim = 256u;
        constexpr U32 kFftCascades = 3u;
        constexpr U32 kFftAtlasSlices = 6u;
        constexpr U32 kFftAtlasMips = 5u; // 256, 128, 64, 32, 16
        constexpr U32 kFoamSimDim = 512u;
        constexpr float kFoamSimSpanM = 160.0f;

        struct alignas(256) OceanSimCbCpu
        {
            std::array<float, 4> cascadePatchSizes{184.0f, 47.0f, 11.0f, 24.0f};
            std::array<float, 4> cascadeKMin{0.0001f, 0.24f, 1.15f, 0.0f};
            std::array<float, 4> cascadeKMax{0.28f, 1.30f, 120.0f, 0.0f};
            std::array<float, 4> windAndDirs{0.85f, -0.52f, 5.0f, 1.0f};
            std::array<float, 4> crossSwellAndSpread{-0.52f, -0.85f, 0.12f, 8.5f};
            std::array<float, 4> spectralWeights{0.55f, 1.05f, 0.90f, 0.65f};
            std::array<float, 4> choppinessScales{0.82f, 1.05f, 0.72f, 1.0f};
            std::array<float, 4> foamOriginAndDelta{0.0f, 0.0f, 0.0f, 0.0f};
            std::array<float, 4> foamSpanAndDt{kFoamSimSpanM, 0.016f, 0.0f, 0.0f};
            std::array<float, 4> foamWindAndWaterZ{0.0f, 0.0f, 20.0f, 0.0f};
            std::array<float, 4> foamTerrainAndFlags{0.0f, 0.0f, 1.0f, 0.0f};
        };
        static_assert(sizeof(OceanSimCbCpu) == 256u, "OceanSimCbCpu must be 256B aligned");

        bool createTex2DArrayDefault(
            ID3D12Device* dev,
            U32 dim,
            U32 slices,
            U32 mips,
            DXGI_FORMAT fmt,
            D3D12_RESOURCE_STATES initState,
            const wchar_t* name,
            ID3D12Resource** outRes) noexcept
        {
            if (*outRes) return true;
            D3D12_HEAP_PROPERTIES hp = {};
            hp.Type = D3D12_HEAP_TYPE_DEFAULT;
            hp.CreationNodeMask = 1u;
            hp.VisibleNodeMask = 1u;
            D3D12_RESOURCE_DESC desc = {};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            desc.Width = dim;
            desc.Height = dim;
            desc.DepthOrArraySize = static_cast<UINT16>(slices);
            desc.MipLevels = static_cast<UINT16>(mips);
            desc.Format = fmt;
            desc.SampleDesc.Count = 1u;
            desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            if (FAILED(dev->CreateCommittedResource(
                    &hp, D3D12_HEAP_FLAG_NONE, &desc, initState, nullptr,
                    IID_PPV_ARGS(outRes))) ||
                !*outRes)
            {
                return false;
            }
            (void)(*outRes)->SetName(name);
            return true;
        }

        void syncOceanUnifiedSrvsLocked(
            FiredodoD3D12NativeCutoverState& st,
            DirectNativeNextGenState& ng,
            ID3D12Resource* activeFoamSimTex,
            U32 currentFrameSlot) noexcept
        {
            if (!st.directPresentDevice || !st.directPresentSrvMasterHeap || !st.directPresentSrvHeap ||
                st.directPresentSrvDescriptorSize == 0u)
            {
                return;
            }
            ID3D12Device* dev = st.directPresentDevice;
            const U32 region = currentFrameSlot % kDirectNativeSrvFrameRegionCount;

            if (ng.waterFftAtlasD3D12 &&
                (ng.lastBoundWaterFftAtlas != ng.waterFftAtlasD3D12 ||
                 ng.lastBoundWaterFftAtlasHeap != st.directPresentSrvMasterHeap))
            {
                D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
                srvDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
                srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                srvDesc.Texture2DArray.MostDetailedMip = 0u;
                srvDesc.Texture2DArray.MipLevels = kFftAtlasMips;
                srvDesc.Texture2DArray.FirstArraySlice = 0u;
                srvDesc.Texture2DArray.ArraySize = kFftAtlasSlices;

                D3D12_CPU_DESCRIPTOR_HANDLE masterCpu =
                    st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
                masterCpu.ptr += static_cast<SIZE_T>(kDirectNativeWaterFftAtlasSrvSlot) *
                                 st.directPresentSrvDescriptorSize;
                dev->CreateShaderResourceView(ng.waterFftAtlasD3D12, &srvDesc, masterCpu);
                firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWaterFftAtlasSrvSlot);

                const D3D12_CPU_DESCRIPTOR_HANDLE curSlotCpu = unifiedSvCpuHandle(
                    st.directPresentSrvHeap, st.directPresentSrvDescriptorSize,
                    region, 0u, kDirectNativeWaterFftAtlasSrvSlot);
                dev->CopyDescriptorsSimple(
                    1u, curSlotCpu, masterCpu, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

                ng.lastBoundWaterFftAtlas = ng.waterFftAtlasD3D12;
                ng.lastBoundWaterFftAtlasHeap = st.directPresentSrvMasterHeap;
            }

            if (activeFoamSimTex &&
                (ng.lastBoundWaterFoamSim != activeFoamSimTex ||
                 ng.lastBoundWaterFoamSimHeap != st.directPresentSrvMasterHeap))
            {
                D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
                srvDesc.Format = DXGI_FORMAT_R16G16_FLOAT;
                srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                srvDesc.Texture2D.MostDetailedMip = 0u;
                srvDesc.Texture2D.MipLevels = 1u;

                D3D12_CPU_DESCRIPTOR_HANDLE masterCpu =
                    st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
                masterCpu.ptr += static_cast<SIZE_T>(kDirectNativeWaterFoamSimSrvSlot) *
                                 st.directPresentSrvDescriptorSize;
                dev->CreateShaderResourceView(activeFoamSimTex, &srvDesc, masterCpu);
                firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWaterFoamSimSrvSlot);

                const D3D12_CPU_DESCRIPTOR_HANDLE curSlotCpu = unifiedSvCpuHandle(
                    st.directPresentSrvHeap, st.directPresentSrvDescriptorSize,
                    region, 0u, kDirectNativeWaterFoamSimSrvSlot);
                dev->CopyDescriptorsSimple(
                    1u, curSlotCpu, masterCpu, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

                ng.lastBoundWaterFoamSim = activeFoamSimTex;
                ng.lastBoundWaterFoamSimHeap = st.directPresentSrvMasterHeap;
            }
        }
    } // anonymous namespace

    bool ensureDirectNativeWaterOceanSimResourcesLocked(
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        if (!dev || ng.waterOceanSimInitFailed)
        {
            return false;
        }
        if (ng.waterOceanSimRootSig && ng.waterFftInitPso && ng.waterFftTimePso &&
            ng.waterFftHorizPso && ng.waterFftVertAssemblePso && ng.waterFftMipDownPso &&
            ng.waterFoamSimPso && ng.waterFftH0D3D12 && ng.waterFftSpecAD3D12 &&
            ng.waterFftSpecBD3D12 && ng.waterFftTempAD3D12 && ng.waterFftTempBD3D12 &&
            ng.waterFftAtlasD3D12 && ng.waterFoamSimD3D12[0] && ng.waterFoamSimD3D12[1] &&
            ng.waterOceanCbUpload[0] && ng.waterOceanCbUpload[1] && ng.waterOceanCbUpload[2])
        {
            return true;
        }

        constexpr D3D12_RESOURCE_STATES kSrvAll =
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

        if (!createTex2DArrayDefault(dev, kFftDim, kFftCascades, 1u, DXGI_FORMAT_R16G16B16A16_FLOAT,
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, L"Firedodo_WaterFftH0", &ng.waterFftH0D3D12) ||
            !createTex2DArrayDefault(dev, kFftDim, kFftCascades, 1u, DXGI_FORMAT_R16G16B16A16_FLOAT,
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, L"Firedodo_WaterFftSpecA", &ng.waterFftSpecAD3D12) ||
            !createTex2DArrayDefault(dev, kFftDim, kFftCascades, 1u, DXGI_FORMAT_R16G16B16A16_FLOAT,
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, L"Firedodo_WaterFftSpecB", &ng.waterFftSpecBD3D12) ||
            !createTex2DArrayDefault(dev, kFftDim, kFftCascades, 1u, DXGI_FORMAT_R16G16B16A16_FLOAT,
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, L"Firedodo_WaterFftTempA", &ng.waterFftTempAD3D12) ||
            !createTex2DArrayDefault(dev, kFftDim, kFftCascades, 1u, DXGI_FORMAT_R16G16B16A16_FLOAT,
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, L"Firedodo_WaterFftTempB", &ng.waterFftTempBD3D12) ||
            !createTex2DArrayDefault(dev, kFftDim, kFftAtlasSlices, kFftAtlasMips, DXGI_FORMAT_R16G16B16A16_FLOAT,
                kSrvAll, L"Firedodo_WaterFftAtlas6x5Mip", &ng.waterFftAtlasD3D12) ||
            !createTex2DArrayDefault(dev, kFoamSimDim, 1u, 1u, DXGI_FORMAT_R16G16_FLOAT,
                kSrvAll, L"Firedodo_WaterFoamSim0", &ng.waterFoamSimD3D12[0]) ||
            !createTex2DArrayDefault(dev, kFoamSimDim, 1u, 1u, DXGI_FORMAT_R16G16_FLOAT,
                kSrvAll, L"Firedodo_WaterFoamSim1", &ng.waterFoamSimD3D12[1]))
        {
            ng.waterOceanSimInitFailed = true;
            return false;
        }

        for (U32 i = 0u; i < 3u; ++i)
        {
            if (!ng.waterOceanCbUpload[i])
            {
                D3D12_HEAP_PROPERTIES upHeap = {};
                upHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
                upHeap.CreationNodeMask = 1u;
                upHeap.VisibleNodeMask = 1u;
                D3D12_RESOURCE_DESC cbDesc = {};
                cbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                cbDesc.Width = sizeof(OceanSimCbCpu);
                cbDesc.Height = 1u;
                cbDesc.DepthOrArraySize = 1u;
                cbDesc.MipLevels = 1u;
                cbDesc.Format = DXGI_FORMAT_UNKNOWN;
                cbDesc.SampleDesc.Count = 1u;
                cbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                if (FAILED(dev->CreateCommittedResource(
                        &upHeap, D3D12_HEAP_FLAG_NONE, &cbDesc,
                        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                        IID_PPV_ARGS(&ng.waterOceanCbUpload[i]))) ||
                    !ng.waterOceanCbUpload[i])
                {
                    ng.waterOceanSimInitFailed = true;
                    return false;
                }
                const D3D12_RANGE readNone{0u, 0u};
                if (FAILED(ng.waterOceanCbUpload[i]->Map(0u, &readNone, &ng.waterOceanCbMapped[i])) ||
                    !ng.waterOceanCbMapped[i])
                {
                    ng.waterOceanSimInitFailed = true;
                    return false;
                }
            }
        }

        if (!ng.waterOceanSimRootSig)
        {
            D3D12_DESCRIPTOR_RANGE srvRange = {};
            srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            srvRange.NumDescriptors = 3u;
            srvRange.BaseShaderRegister = 0u;

            D3D12_DESCRIPTOR_RANGE uavRange = {};
            uavRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
            uavRange.NumDescriptors = 2u;
            uavRange.BaseShaderRegister = 0u;

            D3D12_ROOT_PARAMETER params[4] = {};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
            params[0].Descriptor.ShaderRegister = 0u;
            params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            params[1].Constants.ShaderRegister = 1u;
            params[1].Constants.Num32BitValues = 4u;
            params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[2].DescriptorTable.NumDescriptorRanges = 1u;
            params[2].DescriptorTable.pDescriptorRanges = &srvRange;
            params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[3].DescriptorTable.NumDescriptorRanges = 1u;
            params[3].DescriptorTable.pDescriptorRanges = &uavRange;
            params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_STATIC_SAMPLER_DESC samplers[2] = {};
            samplers[0].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
            samplers[0].AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
            samplers[0].AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
            samplers[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
            samplers[0].MaxLOD = D3D12_FLOAT32_MAX;
            samplers[0].ShaderRegister = 0u;
            samplers[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            samplers[1] = samplers[0];
            samplers[1].AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            samplers[1].AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            samplers[1].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            samplers[1].ShaderRegister = 1u;

            D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
            rsDesc.NumParameters = 4u;
            rsDesc.pParameters = params;
            rsDesc.NumStaticSamplers = 2u;
            rsDesc.pStaticSamplers = samplers;

            ID3DBlob* sigBlob = nullptr;
            ID3DBlob* errBlob = nullptr;
            const HRESULT serHr = D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
            if (errBlob) errBlob->Release();
            if (FAILED(serHr) || !sigBlob)
            {
                if (sigBlob) sigBlob->Release();
                ng.waterOceanSimInitFailed = true;
                return false;
            }
            const HRESULT rsHr = dev->CreateRootSignature(
                0u, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(),
                IID_PPV_ARGS(&ng.waterOceanSimRootSig));
            sigBlob->Release();
            if (FAILED(rsHr) || !ng.waterOceanSimRootSig)
            {
                ng.waterOceanSimInitFailed = true;
                return false;
            }
            (void)ng.waterOceanSimRootSig->SetName(L"Firedodo_WaterOceanSimRootSig");
        }

        auto compileCsPso = [&](const char* cacheKey, const char* hlsl, const char* entry, ID3D12PipelineState** outPso) noexcept -> bool {
            if (*outPso) return true;
            std::vector<std::uint8_t> csBytes;
            if (!compileDirectNativeHlslCached(cacheKey, hlsl, entry, "cs_5_0", csBytes) || csBytes.empty())
            {
                return false;
            }
            D3D12_COMPUTE_PIPELINE_STATE_DESC psoDesc = {};
            psoDesc.pRootSignature = ng.waterOceanSimRootSig;
            psoDesc.CS = {csBytes.data(), csBytes.size()};
            return SUCCEEDED(dev->CreateComputePipelineState(&psoDesc, IID_PPV_ARGS(outPso))) && (*outPso != nullptr);
        };

        const char* fftHlsl = firedodoGetNativeWaterOceanFftHlsl();
        const char* foamHlsl = firedodoGetNativeWaterFoamSimHlsl();
        if (!compileCsPso("water_ocean_fft_init_cs_v1", fftHlsl, "CSOceanInitSpectrum", &ng.waterFftInitPso) ||
            !compileCsPso("water_ocean_fft_time_cs_v1", fftHlsl, "CSOceanTimeSpectrum", &ng.waterFftTimePso) ||
            !compileCsPso("water_ocean_fft_horiz_cs_v1", fftHlsl, "CSOceanFftHorizontal", &ng.waterFftHorizPso) ||
            !compileCsPso("water_ocean_fft_vert_cs_v1", fftHlsl, "CSOceanFftVerticalAssemble", &ng.waterFftVertAssemblePso) ||
            !compileCsPso("water_ocean_fft_mip_cs_v1", fftHlsl, "CSOceanMipDownsample", &ng.waterFftMipDownPso) ||
            !compileCsPso("water_ocean_foam_sim_cs_v1", foamHlsl, "CSOceanFoamSim", &ng.waterFoamSimPso))
        {
            ng.waterOceanSimInitFailed = true;
            return false;
        }
        return true;
    }

    bool recordDirectNativeWaterOceanSimPassLocked(
        const DirectNativeWaterOceanSimContext& ctx) noexcept
    {
        static const int sWaterFftEnvOverride = []() noexcept -> int {
            const char* env = std::getenv("FIREDODO_D3D12_WATER_FFT_AB");
            if (!env || env[0] == '\0') return -1;
            if (env[0] == '0' || env[0] == 'f' || env[0] == 'F' || _stricmp(env, "off") == 0) return 0;
            return 1;
        }();
        if (sWaterFftEnvOverride == 0)
        {
            ctx.ng.waterFftAtlasValid = false;
            ctx.ng.waterFoamSimValid = false;
            return false;
        }
        if (!ctx.cmdList || !ctx.st.directPresentDevice || !ctx.st.directPresentSrvHeap ||
            ctx.st.directPresentSrvDescriptorSize == 0u)
        {
            return false;
        }

        const float waveStrength = ctx.weatherSnap.active
            ? std::clamp(ctx.weatherSnap.waterWaveStrength, 0.0f, 1.5f)
            : (ctx.weatherSnap.enhancedEepActive ? std::clamp(ctx.weatherSnap.waterWaveStrength, 0.0f, 1.5f) : 0.0f);
        if (waveStrength <= 1e-3f)
        {
            ctx.ng.waterFftAtlasValid = false;
            ctx.ng.waterFoamSimValid = false;
            return false;
        }

        if (!ensureDirectNativeWaterOceanSimResourcesLocked(ctx.st, ctx.ng))
        {
            return false;
        }

        ID3D12Device* dev = ctx.st.directPresentDevice;
        const U32 slot = ctx.frameSlot % kDirectNativeSrvFrameRegionCount;

        // Compute dominant wave directions & wind energy matching firedodoEvalRegionWaterGerstner
        const float w1x = std::clamp(ctx.eepWaterWaveDirs[0], -20.0f, 20.0f);
        const float w1y = std::clamp(ctx.eepWaterWaveDirs[1], -20.0f, 20.0f);
        const float w2x = std::clamp(ctx.eepWaterWaveDirs[2], -20.0f, 20.0f);
        const float w2y = std::clamp(ctx.eepWaterWaveDirs[3], -20.0f, 20.0f);
        const float windX = std::isfinite(ctx.weatherSnap.windXY[0]) ? ctx.weatherSnap.windXY[0] : 0.0f;
        const float windY = std::isfinite(ctx.weatherSnap.windXY[1]) ? ctx.weatherSnap.windXY[1] : 0.0f;
        const float windSpd = std::sqrt(windX * windX + windY * windY);

        const float pRawX = w1x + windX * 0.45f;
        const float pRawY = w1y + windY * 0.45f;
        const float pRawLen = std::sqrt(pRawX * pRawX + pRawY * pRawY);
        const float dom1X = (pRawLen > 1e-4f) ? (pRawX / pRawLen) : 0.85f;
        const float dom1Y = (pRawLen > 1e-4f) ? (pRawY / pRawLen) : -0.52f;

        const float d2Len = std::sqrt(w2x * w2x + w2y * w2y);
        float dom2X = (d2Len > 1e-4f) ? (w2x / d2Len) : (dom1X * 0.5736f - dom1Y * 0.8192f);
        float dom2Y = (d2Len > 1e-4f) ? (w2y / d2Len) : (dom1X * 0.8192f + dom1Y * 0.5736f);
        const float d12Abs = std::fabs(dom2X * dom1X + dom2Y * dom1Y);
        if (d12Abs > 0.86f)
        {
            const float rotX = dom1X * 0.6157f - dom1Y * 0.7880f;
            const float rotY = dom1X * 0.7880f + dom1Y * 0.6157f;
            const float blend = std::clamp((d12Abs - 0.86f) / 0.13f, 0.0f, 1.0f);
            dom2X = dom2X + (rotX - dom2X) * blend;
            dom2Y = dom2Y + (rotY - dom2Y) * blend;
            const float rLen = std::sqrt(dom2X * dom2X + dom2Y * dom2Y);
            if (rLen > 1e-4f) { dom2X /= rLen; dom2Y /= rLen; }
        }

        const float scaleMod = std::clamp(2.0f / std::max(ctx.eepWaterNormalScaleX, 0.25f), 0.72f, 1.35f);
        const float longW = std::clamp(ctx.weatherSnap.waterWaveLongWeight, 0.0f, 2.0f);
        const float midW = std::clamp(ctx.weatherSnap.waterWaveMidWeight, 0.0f, 2.0f);
        const float chopW = std::clamp(ctx.weatherSnap.waterWaveChopWeight, 0.0f, 2.0f);
        const float steepMul = std::clamp(ctx.weatherSnap.waterWaveSteepness, 0.10f, 1.40f);
        const float crossSwell = std::clamp(ctx.weatherSnap.waterWaveCrossSwell, 0.0f, 1.0f);
        const float spreadExp = std::clamp(ctx.weatherSnap.waterWaveSpreadExp, 2.0f, 14.0f);
        const float phaseTime = std::isfinite(ctx.weatherSnap.waterWavePhaseTimeSec)
            ? ctx.weatherSnap.waterWavePhaseTimeSec : 0.0f;
        const float effWindU10 = std::clamp(std::max(windSpd, 2.4f + waveStrength * 4.8f), 2.2f, 26.0f);

        const float windBeaufort = std::clamp((windSpd - 2.4f) / (14.0f - 2.4f), 0.0f, 1.0f);
        const float smoothBeaufort = windBeaufort * windBeaufort * (3.0f - 2.0f * windBeaufort);
        const float rainLift = std::sqrt(smoothBeaufort);
        const float seaState = std::clamp(
            rainLift * 0.68f + (rainLift * std::clamp(waveStrength, 0.0f, 1.0f)) * 0.32f, 0.0f, 1.0f);

        // Snap foam sim origin to exact texel steps (160m / 512 = 0.3125m) for zero camera-motion swim
        constexpr float kFoamTexelM = kFoamSimSpanM / static_cast<float>(kFoamSimDim);
        const float curOriginX = std::floor(ctx.camOrigin[0] / kFoamTexelM) * kFoamTexelM;
        const float curOriginY = std::floor(ctx.camOrigin[1] / kFoamTexelM) * kFoamTexelM;

        const bool resetSerialChanged = (ctx.ng.waterOceanLastResetSerial != ctx.weatherSnap.historyResetSerial);
        const float jumpDistSq =
            (curOriginX - ctx.ng.waterFoamSimOriginXY[0]) * (curOriginX - ctx.ng.waterFoamSimOriginXY[0]) +
            (curOriginY - ctx.ng.waterFoamSimOriginXY[1]) * (curOriginY - ctx.ng.waterFoamSimOriginXY[1]);
        const bool resetFoamHistory = !ctx.ng.waterFoamSimValid || ctx.worldTeleported || resetSerialChanged ||
            (jumpDistSq > (kFoamSimSpanM * 0.65f) * (kFoamSimSpanM * 0.65f));

        float dtSec = 0.0f;
        if (ctx.ng.waterOceanLastPhaseTimeSec >= 0.0f && !resetFoamHistory)
        {
            const float rawDt = phaseTime - ctx.ng.waterOceanLastPhaseTimeSec;
            if (rawDt >= 0.0f && rawDt < 0.25f)
            {
                dtSec = std::clamp(rawDt, 0.0f, 0.066f);
            }
            else if (rawDt < -1e-4f || rawDt >= 0.25f)
            {
                dtSec = 0.016f;
            }
        }
        const float reprojDu = resetFoamHistory ? 0.0f : ((curOriginX - ctx.ng.waterFoamSimOriginXY[0]) / kFoamSimSpanM);
        const float reprojDv = resetFoamHistory ? 0.0f : ((curOriginY - ctx.ng.waterFoamSimOriginXY[1]) / kFoamSimSpanM);

        ctx.ng.waterFoamSimOriginXY = {curOriginX, curOriginY};
        ctx.ng.waterOceanLastPhaseTimeSec = phaseTime;
        ctx.ng.waterOceanLastResetSerial = ctx.weatherSnap.historyResetSerial;
        if (resetFoamHistory)
        {
            ctx.ng.waterFoamSimFrameCount = 0u;
        }
        ++ctx.ng.waterFoamSimFrameCount;

        // Check if initial spectrum h0(k) needs re-bake (only when wind/spectral settings shift noticeably!)
        const std::array<float, 8> curSpecSig{
            effWindU10, dom1X, dom1Y, waveStrength * scaleMod,
            longW, midW, chopW, crossSwell * 10.0f + spreadExp * 0.1f};
        bool needInitSpec = !ctx.ng.waterFftH0Valid;
        if (!needInitSpec)
        {
            for (std::size_t i = 0u; i < curSpecSig.size(); ++i)
            {
                if (std::fabs(curSpecSig[i] - ctx.ng.waterFftCachedSpecSig[i]) > 0.025f)
                {
                    needInitSpec = true;
                    break;
                }
            }
        }

        OceanSimCbCpu cb{};
        cb.cascadePatchSizes = {184.0f, 47.0f, 11.0f, 24.0f};
        cb.cascadeKMin = {0.0001f, 0.24f, 1.15f, waveStrength};
        cb.cascadeKMax = {0.28f, 1.30f, 120.0f, phaseTime};
        cb.windAndDirs = {dom1X, dom1Y, effWindU10, scaleMod};
        cb.crossSwellAndSpread = {dom2X, dom2Y, crossSwell, spreadExp};
        cb.spectralWeights = {longW, midW, chopW, steepMul};
        cb.choppinessScales = {
            std::clamp(0.84f * steepMul, 0.15f, 1.35f),
            std::clamp(1.08f * steepMul, 0.18f, 1.55f),
            std::clamp(0.76f * steepMul, 0.14f, 1.20f),
            std::clamp(ctx.geoWaveAmpScale, 0.0f, 1.5f)};
        cb.foamOriginAndDelta = {curOriginX, curOriginY, reprojDu, reprojDv};
        cb.foamSpanAndDt = {kFoamSimSpanM, dtSec, seaState, std::clamp(ctx.shoreFoamStrength, 0.0f, 1.5f)};
        cb.foamWindAndWaterZ = {
            windX, windY, ctx.primaryWaterHeightZ,
            ctx.terrainHeightValid ? ctx.terrainInvSizeM : 0.0f};
        cb.foamTerrainAndFlags = {
            ctx.terrainOriginXY[0], ctx.terrainOriginXY[1],
            resetFoamHistory ? 1.0f : 0.0f, phaseTime};

        std::memcpy(ctx.ng.waterOceanCbMapped[slot], &cb, sizeof(cb));

        const U32 scratchBase = kUnifiedPostPassesBase + kUnifiedWaterOceanSimOffset;
        auto cpuAt = [&](U32 localOff) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
            return unifiedSvCpuHandle(
                ctx.st.directPresentSrvHeap, ctx.st.directPresentSrvDescriptorSize,
                slot, scratchBase, localOff);
        };
        auto gpuAt = [&](U32 localOff) noexcept -> D3D12_GPU_DESCRIPTOR_HANDLE {
            return unifiedSvGpuHandle(
                ctx.st.directPresentSrvHeap, ctx.st.directPresentSrvDescriptorSize,
                slot, scratchBase, localOff);
        };

        auto makeArrSrv = [&](ID3D12Resource* res, U32 slices, U32 mip, U32 mipCount, U32 off) noexcept {
            D3D12_SHADER_RESOURCE_VIEW_DESC d = {};
            d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
            d.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            d.Texture2DArray.MostDetailedMip = mip;
            d.Texture2DArray.MipLevels = mipCount;
            d.Texture2DArray.FirstArraySlice = 0u;
            d.Texture2DArray.ArraySize = slices;
            dev->CreateShaderResourceView(res, &d, cpuAt(off));
        };
        auto makeArrUav = [&](ID3D12Resource* res, U32 slices, U32 mip, U32 off) noexcept {
            D3D12_UNORDERED_ACCESS_VIEW_DESC d = {};
            d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            d.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
            d.Texture2DArray.MipSlice = mip;
            d.Texture2DArray.FirstArraySlice = 0u;
            d.Texture2DArray.ArraySize = slices;
            dev->CreateUnorderedAccessView(res, nullptr, &d, cpuAt(off));
        };

        const U32 writeIdx = ctx.ng.waterFoamSimWriteIdx & 1u;
        const U32 readIdx = 1u - writeIdx;

        // Populate strictly separated SRV block [0..13] and UAV block [14..25] (zero SRV/UAV mixing in any table range!)
        // SRV block [0..13]:
        makeArrSrv(ctx.ng.waterFftH0D3D12, kFftCascades, 0u, 1u, 0u);
        makeArrSrv(ctx.ng.waterFftSpecAD3D12, kFftCascades, 0u, 1u, 1u);
        makeArrSrv(ctx.ng.waterFftSpecBD3D12, kFftCascades, 0u, 1u, 2u);
        makeArrSrv(ctx.ng.waterFftTempAD3D12, kFftCascades, 0u, 1u, 3u);
        makeArrSrv(ctx.ng.waterFftTempBD3D12, kFftCascades, 0u, 1u, 4u);
        for (U32 m = 0u; m < 4u; ++m)
        {
            makeArrSrv(ctx.ng.waterFftAtlasD3D12, kFftAtlasSlices, m, 1u, 5u + m);
        }
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC fSrv = {};
            fSrv.Format = DXGI_FORMAT_R16G16_FLOAT;
            fSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            fSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            fSrv.Texture2D.MipLevels = 1u;
            dev->CreateShaderResourceView(ctx.ng.waterFoamSimD3D12[readIdx], &fSrv, cpuAt(9u));
        }
        makeArrSrv(ctx.ng.waterFftAtlasD3D12, kFftAtlasSlices, 0u, kFftAtlasMips, 10u);
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC tSrv = {};
            tSrv.Format = DXGI_FORMAT_R32_FLOAT;
            tSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            tSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            tSrv.Texture2D.MipLevels = 1u;
            ID3D12Resource* terrainRes = (ctx.terrainHeightValid && ctx.ng.waterTerrainHeightD3D12)
                ? ctx.ng.waterTerrainHeightD3D12 : nullptr;
            dev->CreateShaderResourceView(terrainRes, &tSrv, cpuAt(11u));
            dev->CreateShaderResourceView(terrainRes, &tSrv, cpuAt(12u));
            dev->CreateShaderResourceView(terrainRes, &tSrv, cpuAt(13u));
        }
        // UAV block [14..25]:
        makeArrUav(ctx.ng.waterFftH0D3D12, kFftCascades, 0u, 14u);
        makeArrUav(ctx.ng.waterFftSpecAD3D12, kFftCascades, 0u, 15u);
        makeArrUav(ctx.ng.waterFftSpecBD3D12, kFftCascades, 0u, 16u);
        makeArrUav(ctx.ng.waterFftTempAD3D12, kFftCascades, 0u, 17u);
        makeArrUav(ctx.ng.waterFftTempBD3D12, kFftCascades, 0u, 18u);
        makeArrUav(ctx.ng.waterFftAtlasD3D12, kFftAtlasSlices, 0u, 19u);
        for (U32 m = 0u; m < 4u; ++m)
        {
            makeArrUav(ctx.ng.waterFftAtlasD3D12, kFftAtlasSlices, m + 1u, 20u + m);
        }
        {
            D3D12_UNORDERED_ACCESS_VIEW_DESC fUav = {};
            fUav.Format = DXGI_FORMAT_R16G16_FLOAT;
            fUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            dev->CreateUnorderedAccessView(ctx.ng.waterFoamSimD3D12[writeIdx], nullptr, &fUav, cpuAt(24u));
            dev->CreateUnorderedAccessView(ctx.ng.waterFoamSimD3D12[writeIdx], nullptr, &fUav, cpuAt(25u));
        }

        constexpr D3D12_RESOURCE_STATES kSrvAll =
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        constexpr D3D12_RESOURCE_STATES kSrvCs = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        constexpr D3D12_RESOURCE_STATES kUav = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;

        auto pushTransition = [&](ID3D12Resource* res, UINT sub, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) noexcept {
            D3D12_RESOURCE_BARRIER b = {};
            b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b.Transition.pResource = res;
            b.Transition.Subresource = sub;
            b.Transition.StateBefore = before;
            b.Transition.StateAfter = after;
            ctx.cmdList->ResourceBarrier(1u, &b);
            ++ctx.perf.resourceBarrierCalls;
            ++ctx.perf.resourceTransitionsCount;
        };

        ctx.cmdList->SetComputeRootSignature(ctx.ng.waterOceanSimRootSig);
        ctx.cmdList->SetComputeRootConstantBufferView(0u, ctx.ng.waterOceanCbUpload[slot]->GetGPUVirtualAddress());
        const U32 zeroPassConsts[4] = {0u, kFftDim, kFftAtlasSlices, 0u};
        ctx.cmdList->SetComputeRoot32BitConstants(1u, 4u, zeroPassConsts, 0u);

        // Pass 1: JONSWAP/TMA Initial Spectrum h0(k) (dirty-cached)
        if (needInitSpec)
        {
            pushTransition(ctx.ng.waterFftH0D3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, kSrvCs, kUav);
            ctx.cmdList->SetPipelineState(ctx.ng.waterFftInitPso);
            ctx.cmdList->SetComputeRootDescriptorTable(2u, gpuAt(9u));
            ctx.cmdList->SetComputeRootDescriptorTable(3u, gpuAt(14u));
            ctx.cmdList->Dispatch(kFftDim / 8u, kFftDim / 8u, kFftCascades);
            pushTransition(ctx.ng.waterFftH0D3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, kUav, kSrvCs);
            ctx.ng.waterFftH0Valid = true;
            ctx.ng.waterFftCachedSpecSig = curSpecSig;
        }

        // Pass 2: Time Evolution -> SpecA, SpecB
        {
            D3D12_RESOURCE_BARRIER b[2] = {};
            b[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b[0].Transition = {ctx.ng.waterFftSpecAD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, kSrvCs, kUav};
            b[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b[1].Transition = {ctx.ng.waterFftSpecBD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, kSrvCs, kUav};
            ctx.cmdList->ResourceBarrier(2u, b);
            ++ctx.perf.resourceBarrierCalls;
            ctx.perf.resourceTransitionsCount += 2u;

            ctx.cmdList->SetPipelineState(ctx.ng.waterFftTimePso);
            ctx.cmdList->SetComputeRootDescriptorTable(2u, gpuAt(0u));
            ctx.cmdList->SetComputeRootDescriptorTable(3u, gpuAt(15u));
            ctx.cmdList->Dispatch(kFftDim / 8u, kFftDim / 8u, kFftCascades);

            b[0].Transition.StateBefore = kUav; b[0].Transition.StateAfter = kSrvCs;
            b[1].Transition.StateBefore = kUav; b[1].Transition.StateAfter = kSrvCs;
            ctx.cmdList->ResourceBarrier(2u, b);
            ++ctx.perf.resourceBarrierCalls;
            ctx.perf.resourceTransitionsCount += 2u;
        }

        // Pass 3: Shared-Memory 256-Point Horizontal Radix-2 IFFT -> TempA, TempB
        {
            D3D12_RESOURCE_BARRIER b[2] = {};
            b[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b[0].Transition = {ctx.ng.waterFftTempAD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, kSrvCs, kUav};
            b[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b[1].Transition = {ctx.ng.waterFftTempBD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, kSrvCs, kUav};
            ctx.cmdList->ResourceBarrier(2u, b);
            ++ctx.perf.resourceBarrierCalls;
            ctx.perf.resourceTransitionsCount += 2u;

            ctx.cmdList->SetPipelineState(ctx.ng.waterFftHorizPso);
            ctx.cmdList->SetComputeRootDescriptorTable(2u, gpuAt(1u));
            ctx.cmdList->SetComputeRootDescriptorTable(3u, gpuAt(17u));
            ctx.cmdList->Dispatch(1u, kFftDim, kFftCascades);

            b[0].Transition.StateBefore = kUav; b[0].Transition.StateAfter = kSrvCs;
            b[1].Transition.StateBefore = kUav; b[1].Transition.StateAfter = kSrvCs;
            ctx.cmdList->ResourceBarrier(2u, b);
            ++ctx.perf.resourceBarrierCalls;
            ctx.perf.resourceTransitionsCount += 2u;
        }

        // Pass 4: Shared-Memory 256-Point Vertical IFFT + Exact Jacobian & Slope Assembly -> Atlas Mip 0
        {
            D3D12_RESOURCE_BARRIER b[kFftAtlasSlices] = {};
            for (U32 s = 0u; s < kFftAtlasSlices; ++s)
            {
                b[s].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                b[s].Transition = {ctx.ng.waterFftAtlasD3D12, s * kFftAtlasMips, kSrvAll, kUav};
            }
            ctx.cmdList->ResourceBarrier(kFftAtlasSlices, b);
            ++ctx.perf.resourceBarrierCalls;
            ctx.perf.resourceTransitionsCount += kFftAtlasSlices;

            ctx.cmdList->SetPipelineState(ctx.ng.waterFftVertAssemblePso);
            ctx.cmdList->SetComputeRootDescriptorTable(2u, gpuAt(3u));
            ctx.cmdList->SetComputeRootDescriptorTable(3u, gpuAt(19u));
            ctx.cmdList->Dispatch(kFftDim, 1u, kFftCascades);

            for (U32 s = 0u; s < kFftAtlasSlices; ++s)
            {
                b[s].Transition.StateBefore = kUav;
                b[s].Transition.StateAfter = kSrvCs;
            }
            ctx.cmdList->ResourceBarrier(kFftAtlasSlices, b);
            ++ctx.perf.resourceBarrierCalls;
            ctx.perf.resourceTransitionsCount += kFftAtlasSlices;
        }

        // Pass 5: Generate Mips 1..4 on 6-slice Ocean Atlas for shimmer-free distant filtering
        ctx.cmdList->SetPipelineState(ctx.ng.waterFftMipDownPso);
        for (U32 m = 1u; m < kFftAtlasMips; ++m)
        {
            const U32 dstDim = kFftDim >> m;
            D3D12_RESOURCE_BARRIER b[kFftAtlasSlices] = {};
            for (U32 s = 0u; s < kFftAtlasSlices; ++s)
            {
                b[s].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                b[s].Transition = {ctx.ng.waterFftAtlasD3D12, m + s * kFftAtlasMips, kSrvAll, kUav};
            }
            ctx.cmdList->ResourceBarrier(kFftAtlasSlices, b);
            ++ctx.perf.resourceBarrierCalls;
            ctx.perf.resourceTransitionsCount += kFftAtlasSlices;

            const U32 mipConsts[4] = {m, dstDim, kFftAtlasSlices, 0u};
            ctx.cmdList->SetComputeRoot32BitConstants(1u, 4u, mipConsts, 0u);
            ctx.cmdList->SetComputeRootDescriptorTable(2u, gpuAt(5u + (m - 1u)));
            ctx.cmdList->SetComputeRootDescriptorTable(3u, gpuAt(20u + (m - 1u)));
            ctx.cmdList->Dispatch((dstDim + 7u) / 8u, (dstDim + 7u) / 8u, kFftAtlasSlices);

            for (U32 s = 0u; s < kFftAtlasSlices; ++s)
            {
                b[s].Transition.StateBefore = kUav;
                b[s].Transition.StateAfter = kSrvCs;
            }
            ctx.cmdList->ResourceBarrier(kFftAtlasSlices, b);
            ++ctx.perf.resourceBarrierCalls;
            ctx.perf.resourceTransitionsCount += kFftAtlasSlices;
        }

        // All 30 subresources of waterFftAtlasD3D12 are now uniformly in kSrvCs -> transition ALL to kSrvAll
        pushTransition(ctx.ng.waterFftAtlasD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, kSrvCs, kSrvAll);

        // Pass 6: Persistent 512x512 Ping-Pong Foam Advection & Dissipation Simulation
        pushTransition(ctx.ng.waterFoamSimD3D12[writeIdx], D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, kSrvAll, kUav);
        ctx.cmdList->SetPipelineState(ctx.ng.waterFoamSimPso);
        ctx.cmdList->SetComputeRoot32BitConstants(1u, 4u, zeroPassConsts, 0u);
        ctx.cmdList->SetComputeRootDescriptorTable(2u, gpuAt(9u));
        ctx.cmdList->SetComputeRootDescriptorTable(3u, gpuAt(24u));
        ctx.cmdList->Dispatch(kFoamSimDim / 8u, kFoamSimDim / 8u, 1u);
        pushTransition(ctx.ng.waterFoamSimD3D12[writeIdx], D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, kUav, kSrvAll);

        syncOceanUnifiedSrvsLocked(ctx.st, ctx.ng, ctx.ng.waterFoamSimD3D12[writeIdx], ctx.frameSlot);

        ctx.ng.waterFoamSimWriteIdx = 1u - writeIdx;
        ctx.ng.waterFftAtlasValid = true;
        ctx.ng.waterFoamSimValid = true;
        return true;
    }

    void releaseDirectNativeWaterOceanSimResourcesLocked(
        DirectNativeNextGenState& ng) noexcept
    {
        auto rel = [](auto*& p) noexcept {
            if (p) { p->Release(); p = nullptr; }
        };
        rel(ng.waterFftInitPso);
        rel(ng.waterFftTimePso);
        rel(ng.waterFftHorizPso);
        rel(ng.waterFftVertAssemblePso);
        rel(ng.waterFftMipDownPso);
        rel(ng.waterFoamSimPso);
        rel(ng.waterOceanSimRootSig);
        rel(ng.waterFftH0D3D12);
        rel(ng.waterFftSpecAD3D12);
        rel(ng.waterFftSpecBD3D12);
        rel(ng.waterFftTempAD3D12);
        rel(ng.waterFftTempBD3D12);
        rel(ng.waterFftAtlasD3D12);
        rel(ng.waterFoamSimD3D12[0]);
        rel(ng.waterFoamSimD3D12[1]);
        for (U32 i = 0u; i < 3u; ++i)
        {
            if (ng.waterOceanCbUpload[i])
            {
                ng.waterOceanCbUpload[i]->Unmap(0u, nullptr);
                ng.waterOceanCbUpload[i]->Release();
                ng.waterOceanCbUpload[i] = nullptr;
            }
            ng.waterOceanCbMapped[i] = nullptr;
        }
        ng.waterOceanSimInitFailed = false;
        ng.waterFftH0Valid = false;
        ng.waterFftAtlasValid = false;
        ng.waterFoamSimValid = false;
        ng.waterFoamSimWriteIdx = 0u;
        ng.waterFoamSimFrameCount = 0u;
        ng.waterOceanLastPhaseTimeSec = -1.0f;
        ng.waterOceanLastResetSerial = 0u;
        ng.lastBoundWaterFftAtlas = nullptr;
        ng.lastBoundWaterFftAtlasHeap = nullptr;
        ng.lastBoundWaterFoamSim = nullptr;
        ng.lastBoundWaterFoamSimHeap = nullptr;
    }
} // namespace firedodo_d3d12_cutover
