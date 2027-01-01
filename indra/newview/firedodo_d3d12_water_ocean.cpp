// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_water_ocean.cpp
 * @brief The waves of the region water, 3 tiles of 256x256 added up with FFT (SRV 8192u), and their foam in two
 *        maps of 512x512 around the camera (SRV 8193u). The sea itself comes from firedodo_weather_sea_state.h.
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_water_ocean.h"
#include "firedodo_d3d12_core_shared_internal.h"
#include "firedodo_d3d12_pso_library_internal.h"
#include "firedodo_d3d12_weather_hlsl_shared_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace firedodo_d3d12_cutover
{
    namespace
    {
        struct WaterWakeStampMailbox
        {
            std::mutex mtx;
            std::array<WaterWakeStampCpu48, kDirectNativeMaxWaterWakeStamps> stamps{};
            U32 count = 0u;
            U64 regionHandle = 0u;
        };

        WaterWakeStampMailbox& waterWakeMailbox() noexcept
        {
            static WaterWakeStampMailbox sMailbox;
            return sMailbox;
        }
    } // namespace

    void publishWaterWakeStamps(
        const WaterWakeStampCpu48* stamps,
        U32 count,
        U64 regionHandle) noexcept
    {
        auto& mb = waterWakeMailbox();
        std::lock_guard<std::mutex> lk(mb.mtx);
        if (!stamps || count == 0u)
        {
            mb.count = 0u;
            mb.regionHandle = 0u;
            return;
        }
        const U32 clamped = std::min(count, kDirectNativeMaxWaterWakeStamps);
        std::memcpy(mb.stamps.data(), stamps, clamped * sizeof(WaterWakeStampCpu48));
        mb.count = clamped;
        mb.regionHandle = regionHandle;
    }

    void firedodoPublishWaterWakeStampsPacked(
        const float* packed12,
        std::uint32_t count,
        std::uint64_t regionHandle) noexcept
    {
        if (!packed12 || count == 0u)
        {
            publishWaterWakeStamps(nullptr, 0u, 0u);
            return;
        }
        static_assert(sizeof(WaterWakeStampCpu48) == 12u * sizeof(float));
        publishWaterWakeStamps(reinterpret_cast<const WaterWakeStampCpu48*>(packed12), count, regionHandle);
    }

    namespace
    {
        struct WaterAvatarNoFoamMailbox
        {
            std::mutex mtx;
            std::array<std::array<float, 4>, 16> avatars{};
            U32 count = 0u;
            U64 regionHandle = 0u;
        };

        WaterAvatarNoFoamMailbox& waterAvatarNoFoamMailbox() noexcept
        {
            static WaterAvatarNoFoamMailbox sMailbox;
            return sMailbox;
        }
    } // namespace

    void firedodoPublishWaterAvatarNoFoamPacked(
        const float* packed4,
        std::uint32_t count,
        std::uint64_t regionHandle) noexcept
    {
        auto& mb = waterAvatarNoFoamMailbox();
        std::lock_guard<std::mutex> lk(mb.mtx);
        if (!packed4 || count == 0u)
        {
            mb.count = 0u;
            mb.regionHandle = 0u;
            return;
        }
        const U32 clamped = std::min<U32>(count, 16u);
        std::memcpy(mb.avatars.data(), packed4, clamped * sizeof(std::array<float, 4>));
        mb.count = clamped;
        mb.regionHandle = regionHandle;
    }

    void firedodoCopyWaterAvatarNoFoam(
        std::uint64_t regionHandle,
        std::array<std::array<float, 4>, 16>& outAvatars) noexcept
    {
        auto& mb = waterAvatarNoFoamMailbox();
        std::lock_guard<std::mutex> lk(mb.mtx);
        if (mb.count == 0u || (regionHandle != 0u && mb.regionHandle != regionHandle))
        {
            outAvatars.fill({0.0f, 0.0f, 0.0f, 0.0f});
            return;
        }
        for (std::size_t i = 0u; i < 16u; ++i)
        {
            outAvatars[i] = (i < mb.count) ? mb.avatars[i] : std::array<float, 4>{0.0f, 0.0f, 0.0f, 0.0f};
        }
    }

    const char* firedodoGetNativeWaterOceanFftHlsl() noexcept
    {
        static const std::string kOceanFftHlsl = std::string(R"(
// ============================================================================
// Firedodo Native D3D12 — the waves of the region water: 3 tiles of 256x256 waves, added up with FFT.
// One spectrum for all three (JONSWAP with Donelan-Banner spread, plus a little old swell). The sea state decides
// its height and length (firedodo_weather_sea_state.h), so nothing here is cut off or turned up afterwards.
// Pack: 2 real fields per complex FFT -> 4 complex channels in 2 RGBA16F textures:
//   SpecA.xy = Dz + i*Dx,  SpecA.zw = Dy + i*Sx
//   SpecB.xy = Sy + i*Jxx, SpecB.zw = Jyy + i*Jxy
// Final 6-slice 5-mip Atlas (SRV 8192u), plain sums that can be added over tiles and averaged over distance:
//   Slices 0..2: (dispX, dispY, dispZ, jXX)
//   Slices 3..5: (slopeX, slopeY, jYY, jXY)
// ============================================================================

cbuffer OceanConstants : register(b0)
{
    float4 uTileM;            // xyz = width of the wave tiles (m), w = depth that sets the pace of the waves (m)
    float4 uBandEdges;        // wave numbers where one tile hands over to the next (rad/m)
    float4 uWindAndTime;      // xy = where the wind waves go, z = time (s), w = how hard the crests are drawn together
    float4 uSwellAndHeight;   // xy = where the old swell goes, z = significant wave height (m), w = trough scale
    float4 uSpectrum;         // x = peak of the wind waves (rad/s), y = their gain, zw = the same for the swell
    float4 uBreaking;         // x = the surface breaks below this fold, y = width of the limit, z = raggedness, w = lean (m)
    float4 uFoamLife;         // xy = share of the fresh and the old foam left after this step, zw = how long they live (s)
    float4 uFoamMiddle;       // middle of the near (xy) and the far map (zw) in the resting water (m)
    float4 uFoamPlace;        // the same two places counted along with the floating foam (m)
    int4   uFoamShift;        // texels that the near (xy) and the far map (zw) have moved since the last picture
    float4 uFoamSpan;         // xy = width of the two maps (m), z = 1 = forget the old foam, w = shore foam strength
    float4 uWaterAndLand;     // x = height of the water, y = 1 / width of the near land map (0 = none), zw = its corner
    float4 uTileOffset01;     // where the region lies in the first (xy) and second tile (zw)
    float4 uTileOffset2;      // xy = the same for the third tile, zw = camera
    float4 uFarLand;          // xy = corner of the far land map, z = 1 / its width (0 = none)
    float4 uSprayStep;        // xy = what a place in the last region is to be moved by (m), z = length of this step (s), w = wind over the waves (m/s)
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

float oceanTileWidth(uint tile)
{
    return max((tile == 0u) ? uTileM.x : ((tile == 1u) ? uTileM.y : uTileM.z), 1.0f);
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

// Share of the energy that goes at this angle from the wind (Donelan-Banner). r = pace over the pace of the biggest
// waves: those go with the wind and make long crests, the short ones spread out to all sides.
float oceanWindSpread(float r, float angle)
{
    float b = (r < 0.95f)
        ? (2.61f * pow(max(r, 0.56f), 1.3f))
        : ((r < 1.6f) ? (2.28f * pow(r, -1.3f)) : pow(10.0f, -0.4f + 0.8393f * pow(r, -1.134f)));
    float c = cosh(min(b * angle, 40.0f));
    return b / (2.0f * tanh(b * kPi) * c * c);
}

// Height and place in its cycle of the wave with mx and my crests across the tile. The heights are the ones of the
// spectrum and only the places are drawn by lot, so every sea is exactly as high and breaks as much as it should.
float2 oceanWaveAtStart(int mx, int my, uint tile)
{
    if ((mx == 0 && my == 0) || mx == -128 || my == -128 || uSwellAndHeight.z <= 2e-3f)
    {
        return float2(0.0f, 0.0f);
    }
    float dk = kTwoPi / oceanTileWidth(tile);
    float2 kVec = float2(float(mx), float(my)) * dk;
    float k = length(kVec);
    float firstTile = 1.0f - smoothstep(uBandEdges.x, uBandEdges.y, k);
    float lastTile = smoothstep(uBandEdges.z, uBandEdges.w, k);
    float gate = (tile == 0u) ? firstTile : ((tile == 1u) ? ((1.0f - firstTile) * (1.0f - lastTile)) : lastTile);
    if (gate <= 1e-5f)
    {
        return float2(0.0f, 0.0f);
    }

    float dOmegaDk = 0.0f;
    float omega = oceanDispersion(k, uTileM.w, dOmegaDk);
    float2 kDir = kVec / k;

    // Wind waves: JONSWAP around the peak of this sea state
    float peak = uSpectrum.x;
    float nearPeak = (omega - peak) / (((omega <= peak) ? 0.07f : 0.09f) * peak);
    float r = omega / peak;
    float invR2 = 1.0f / (r * r);
    float invOmega = 1.0f / omega;
    float wind = uSpectrum.y * invOmega * invOmega * invOmega * invOmega * invOmega
               * exp(-1.25f * min(invR2 * invR2, 60.0f)) * pow(3.3f, exp(-0.5f * nearPeak * nearPeak));
    float windAngle = acos(clamp(dot(kDir, uWindAndTime.xy), -1.0f, 1.0f));

    // Old swell: a narrow band of longer waves from another direction
    float nearSwell = (omega - uSpectrum.z) / (0.10f * uSpectrum.z);
    float swell = uSpectrum.w * exp(-0.5f * nearSwell * nearSwell);
    float swellHalfCos = sqrt(saturate(dot(kDir, uSwellAndHeight.xy) * 0.5f + 0.5f));

    float energy = (wind * oceanWindSpread(r, windAngle) + swell * pow(swellHalfCos, 60.0f) * 1.55155f)
                 * (dOmegaDk / k) * exp(-k * k * 0.00022f) * gate;
    float height = sqrt(max(energy, 0.0f)) * dk;
    float sP, cP;
    sincos(kTwoPi * oceanHash01(uint3(uint(mx & 255), uint(my & 255), tile * 2u + 1u)), sP, cP);
    return float2(cP, sP) * height;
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
    float2 h0Pos = oceanWaveAtStart(mx, my, dtid.z);
    float2 h0Neg = oceanWaveAtStart(-mx, -my, dtid.z);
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
    float2 kVec = float2(float(mx), float(my)) * (kTwoPi / oceanTileWidth(dtid.z));
    float k = length(kVec);

    float4 h0Pack = tInA.Load(int4(dtid.x, dtid.y, dtid.z, 0));
    if (k < 1e-5f)
    {
        uOutA[dtid] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        uOutB[dtid] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    float unusedD;
    float omega = oceanDispersion(k, uTileM.w, unusedD);
    // Fynd 23: Quantize dispersion frequency to an exact integer number of cycles per 14400s (4h)
    // phase wrap period so the FFT ocean never jumps or resets its wave pattern at the 4h boundary.
    const float kWavePeriodSec = 14400.0f;
    const float kOmegaStep = kTwoPi / kWavePeriodSec;
    const float omegaCycles = max(round(omega / kOmegaStep), 1.0f);
    float phase = frac(omegaCycles * (uWindAndTime.z * (1.0f / kWavePeriodSec))) * kTwoPi;
    float sT, cT;
    sincos(phase, sT, cT);

    // h(k, t) = 0.7071 * (h0(k) * e^{-i*omega*t} + conj(h0(-k)) * e^{+i*omega*t})
    // (Using e^{-i*omega*t} makes waves propagate forward with the wind!)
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
    float pull = uWindAndTime.w;
    uOutA[uint3(x, tid, slice)]      = float4(valA.y * pull, valA.z * pull, valA.x, valB.y * pull);
    uOutA[uint3(x, tid, slice + 3u)] = float4(valA.w, valB.x, valB.z * pull, valB.w * pull);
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
// Firedodo Native D3D12 — the foam of the region water, in two maps of 512x512 around the camera.
// Output RGBA16F array (SRV 8193u), slice 0 = 160 m, slice 1 = 640 m:
//   .r = fresh foam on a crest that breaks (lives for about a second)
//   .g = the old foam it leaves behind (2 to 4 seconds)
//   .b = 3D wake wave height (m) on slice 0 (damped 2D wave equation)
//   .a = previous 3D wake wave height (m) on slice 0 for Verlet propagation
// A texel is a piece of the resting water: it rides the waves, so the foam never slides over them. The maps float
// with the wind, so what was written is read back as it was and is never smeared out.
// ============================================================================

cbuffer OceanConstants : register(b0)
{
    float4 uTileM;            // xyz = width of the wave tiles (m), w = depth that sets the pace of the waves (m)
    float4 uBandEdges;        // wave numbers where one tile hands over to the next (rad/m)
    float4 uWindAndTime;      // xy = where the wind waves go, z = time (s), w = how hard the crests are drawn together
    float4 uSwellAndHeight;   // xy = where the old swell goes, z = significant wave height (m), w = trough scale
    float4 uSpectrum;         // x = peak of the wind waves (rad/s), y = their gain, zw = the same for the swell
    float4 uBreaking;         // x = the surface breaks below this fold, y = width of the limit, z = raggedness, w = lean (m)
    float4 uFoamLife;         // xy = share of the fresh and the old foam left after this step, zw = how long they live (s)
    float4 uFoamMiddle;       // middle of the near (xy) and the far map (zw) in the resting water (m)
    float4 uFoamPlace;        // the same two places counted along with the floating foam (m)
    int4   uFoamShift;        // texels that the near (xy) and the far map (zw) have moved since the last picture
    float4 uFoamSpan;         // xy = width of the two maps (m), z = 1 = forget the old foam, w = shore foam strength
    float4 uWaterAndLand;     // x = height of the water, y = 1 / width of the near land map (0 = none), zw = its corner
    float4 uTileOffset01;     // where the region lies in the first (xy) and second tile (zw)
    float4 uTileOffset2;      // xy = the same for the third tile, zw = camera
    float4 uFarLand;          // xy = corner of the far land map, z = 1 / its width (0 = none)
    float4 uSprayStep;        // xy = what a place in the last region is to be moved by (m), z = length of this step (s), w = wind over the waves (m/s)
};

cbuffer SprayConstants : register(b1)
{
    uint  uSprayDrops;    // how many may be in the air
    uint  uSprayDice;     // another number for each picture
    float uCameraHeight;  // above the resting water (m)
    uint  uWakeCount;     // active boat/swimmer wake stamps in t3
};

struct WaterWakeStamp
{
    float4 p0p1;          // xy = previous region XY, zw = current region XY
    float4 dirSpeedKind;  // xy = unit fwd XY, z = horiz speed (m/s), w = 0 swimmer / 1 boat
    float4 sizeStrength;  // x = halfWidth (m), y = halfLength (m), z = strength [0..1.5], w = reserved
};

Texture2DArray<float4>     tOldFoam       : register(t0);
Texture2DArray<float4>     tWaves         : register(t1);
Texture2DArray<float>      tLandHeight    : register(t2);
StructuredBuffer<WaterWakeStamp> gWakeStamps : register(t3);
RWTexture2DArray<float4>   uNewFoam       : register(u0);
RWStructuredBuffer<float4> uCamWaveHeight : register(u1);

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
)") + std::string(firedodoGetWeatherOceanWhitecapSharedHlsl()) + std::string(R"(
// How hard the sea breaks here right now [0..1]. Only the waves of the first tile are long enough to fall over.
// place: the same piece of water counted along with the floating foam. It frays the edges of the foam.
float oceanBreaking(float2 rest, float2 place)
{
    float2 uv = rest / uTileM.x + uTileOffset01.xy;
    float4 a = tWaves.SampleLevel(sLinearWrap, float3(uv, 0.0f), 0.0f);
    float4 b = tWaves.SampleLevel(sLinearWrap, float3(uv, 3.0f), 0.0f);
    float ragged = foamValueNoise(place * 0.35f) * 0.6f + foamValueNoise(place * 0.90f + 9.0f) * 0.4f;
    float limit = uBreaking.x + (ragged - 0.5f) * uBreaking.z;
    return saturate((limit - firedodoOceanFold(float3(a.w, b.z, b.w))) / uBreaking.y)
         * smoothstep(0.0f, 0.25f, a.z / uSwellAndHeight.z);
}

float3 oceanMoveAt(float2 rest)
{
    float3 sum = tWaves.SampleLevel(sLinearWrap, float3(rest / uTileM.x + uTileOffset01.xy, 0.0f), 0.0f).xyz
               + tWaves.SampleLevel(sLinearWrap, float3(rest / uTileM.y + uTileOffset01.zw, 1.0f), 0.0f).xyz
               + tWaves.SampleLevel(sLinearWrap, float3(rest / uTileM.z + uTileOffset2.xy, 2.0f), 0.0f).xyz;
    return firedodoOceanMove(sum, float3(uSwellAndHeight.z, uSwellAndHeight.w, uBreaking.w), uWindAndTime.xy);
}

// How deep the water is, very deep where the land is not known
float oceanDepthAt(float2 worldXY)
{
    return uWaterAndLand.x - firedodoOceanLand(tLandHeight, sLinearClamp, worldXY, uWaterAndLand.zwy, uFarLand.xyz);
}

[numthreads(8, 8, 1)]
void CSOceanFoamSim(uint3 dtid : SV_DispatchThreadID)
{
    if (dtid.x >= 512u || dtid.y >= 512u || dtid.z >= 2u)
    {
        return;
    }
    const bool nearMap = (dtid.z == 0u);
    const float2 fromMiddle = (float2(dtid.xy) - 255.5f) * ((nearMap ? uFoamSpan.x : uFoamSpan.y) * (1.0f / 512.0f));
    const float2 rest = (nearMap ? uFoamMiddle.xy : uFoamMiddle.zw) + fromMiddle;
    const float2 place = (nearMap ? uFoamPlace.xy : uFoamPlace.zw) + fromMiddle;
    const float depthM = oceanDepthAt(rest);
    const float wavesActive = (uSwellAndHeight.z > 0.02f) ? 1.0f : 0.0f;
    const float openSea = wavesActive * smoothstep(0.35f, 1.0f, firedodoOceanDepthFade(depthM, uSwellAndHeight.z));

    float fresh = 0.0f;
    float old = 0.0f;
    float wakeH = 0.0f;
    float wakeHPrev = 0.0f;
    const float dtWake = nearMap ? clamp(-log(max(uFoamLife.x, 1e-4f)) * uFoamLife.z, 0.0f, 0.10f) : 0.0f;
    const int2 before = int2(dtid.xy) + (nearMap ? uFoamShift.xy : uFoamShift.zw);
    if (uFoamSpan.z < 0.5f && all(before >= 0) && all(before < 512))
    {
        const float4 was = tOldFoam.Load(int4(before, int(dtid.z), 0));
        fresh = was.x * uFoamLife.x;
        old = max(was.y * uFoamLife.y, fresh * 0.92f);
        if (openSea > 0.0f)
        {
            fresh = max(fresh, oceanBreaking(rest, place) * openSea);
        }
        // Damped 2D wave equation for propagating 3D boat Kelvin wakes & swimmer ripples on near 160m slice.
        if (nearMap && depthM > 0.02f && dtWake > 1e-5f)
        {
            {
                const float hL = tOldFoam.Load(int4(clamp(before + int2(-1, 0), int2(0, 0), int2(511, 511)), 0, 0)).b;
                const float hR = tOldFoam.Load(int4(clamp(before + int2( 1, 0), int2(0, 0), int2(511, 511)), 0, 0)).b;
                const float hD = tOldFoam.Load(int4(clamp(before + int2(0, -1), int2(0, 0), int2(511, 511)), 0, 0)).b;
                const float hU = tOldFoam.Load(int4(clamp(before + int2(0,  1), int2(0, 0), int2(511, 511)), 0, 0)).b;
                // dx = 160 / 512 = 0.3125 m; target wave speed ~2.6 m/s; clamp c2 <= 0.3136 < 0.50 for strict CFL stability.
                const float cDtOverDx = min(2.6f * dtWake * (512.0f / 160.0f), 0.56f);
                const float c2 = cDtOverDx * cDtOverDx;
                const float damp = clamp(exp(-dtWake * 0.65f), 0.85f, 0.998f);
                const float lap = (hL + hR + hD + hU) - 4.0f * was.b;
                const int edgeDist = int(min(min(dtid.x, 511u - dtid.x), min(dtid.y, 511u - dtid.y)));
                const float sponge = smoothstep(0.0f, 12.0f, float(edgeDist));
                wakeHPrev = was.b * sponge;
                wakeH = clamp((was.b + (was.b - was.a) * damp + c2 * lap) * sponge, -0.45f, 0.45f);
            }
        }
    }
    else if (openSea > 0.0f)
    {
        // Nobody has watched this piece of water yet. The crests run with the wind, so those that break further
        // on now have passed here a moment ago.
        const float2 perSecond = uWindAndTime.xy * (9.81f / uSpectrum.x);
        [loop]
        for (uint i = 0u; i < 24u; ++i)
        {
            const float ago = float(i) * 0.22f;
            const float breaks = oceanBreaking(rest + perSecond * ago, place) * openSea;
            fresh = max(fresh, breaks * exp(-ago / uFoamLife.z));
            old = max(old, breaks * 0.92f * exp(-ago / uFoamLife.w));
        }
    }

    // Surf. The waves fall over and run up the beach as white fronts, one behind the other, and what they leave is
    // gone before the next but one.
    const float surfDepth = firedodoSurfDepth(depthM, uSwellAndHeight.z);
    if (nearMap && wavesActive > 0.5f && uFoamSpan.w > 1e-3f && depthM > -0.10f && surfDepth < 1.65f)
    {
        const float surfZone = smoothstep(1.65f, 0.16f, surfDepth) * smoothstep(-0.08f, 0.08f, depthM);
        const float energy = clamp(uFoamSpan.w, 0.0f, 1.5f) * (0.45f + 0.55f * saturate(uSwellAndHeight.z));
        // A front follows the beach, but it is bent and broken.
        const float bend = foamValueNoise(rest * 0.045f) * 3.0f + foamValueNoise(rest * 0.21f + 7.0f) * 0.9f;
        const float broken = smoothstep(0.22f, 0.52f, foamValueNoise(rest * 0.12f + uWindAndTime.z * 0.11f));
        const float passed = frac((surfDepth * 7.8f + uWindAndTime.z * 1.55f + bend) * (1.0f / 6.2831853f)); // 0 = now
        const float front = (1.0f - smoothstep(0.06f, 0.20f, passed)) * smoothstep(0.0f, 0.02f, passed) * broken;
        const float high = 0.55f + 0.45f * saturate(oceanMoveAt(rest).z / uSwellAndHeight.z * 1.5f + 0.38f);
        fresh = max(fresh, saturate(sqrt(surfZone) * energy * front * high * 0.95f));
        old = max(max(old * uFoamLife.y * uFoamLife.y, fresh * 0.92f), surfZone * energy * 0.14f);
    }
)") + std::string(R"(
    // Boat, watercraft, and swimmer wakes (near 160m map, clipped to water depth > 2cm so hulls on sand stay dry).
    if (nearMap && uWakeCount > 0u && depthM > 0.02f)
    {
        const float wakeNoise = foamValueNoise(place * 0.72f + uWindAndTime.z * 0.17f) * 0.6f +
                                foamValueNoise(place * 1.95f - uWindAndTime.z * 0.23f) * 0.4f;
        const float wakeBreak = smoothstep(0.18f, 0.78f, wakeNoise);
        const float wakeRate = clamp(dtWake * 18.0f, 0.0f, 0.55f);
        [loop]
        for (uint wi = 0u; wi < uWakeCount; ++wi)
        {
            const WaterWakeStamp w = gWakeStamps[wi];
            const float2 p0 = w.p0p1.xy;
            const float2 p1 = w.p0p1.zw;
            const float speed = w.dirSpeedKind.z;
            const float isBoat = w.dirSpeedKind.w;
            const float halfW = max(w.sizeStrength.x, 0.25f);
            const float halfL = max(w.sizeStrength.y, 0.25f);
            const float str = saturate(w.sizeStrength.z);
            const float reach = max(halfL * 2.4f + halfW * 3.0f, 3.2f);
            const float2 lo = min(p0, p1) - reach;
            const float2 hi = max(p0, p1) + reach;
            if (any(rest < lo) || any(rest > hi))
            {
                continue;
            }
            const float2 fwd = w.dirSpeedKind.xy;
            const float2 right = float2(-fwd.y, fwd.x);
            const float2 seg = p1 - p0;
            const float segLenSq = dot(seg, seg);
            const float tSeg = (segLenSq > 1e-6f) ? saturate(dot(rest - p0, seg) / segLenSq) : 1.0f;
            const float2 cp = lerp(p0, p1, tSeg);
            const float2 rel = rest - cp;
            const float along = dot(rel, fwd);
            const float across = abs(dot(rel, right));
            if (isBoat > 0.5f)
            {
                const float spd01 = saturate((speed - 0.35f) / 4.5f);
                const float effStr = str * (0.28f + 0.72f * spd01);
                const float bowBack = halfL - along;
                const float bowArcX = across / max(halfW, 0.35f);
                const float bowDist = abs(bowBack - 0.32f * halfL * bowArcX * bowArcX);
                const float bowBand = (1.0f - smoothstep(0.10f, 0.42f + 0.20f * halfW, bowDist)) *
                    smoothstep(1.35f, 0.85f, bowArcX) * step(-0.25f, bowBack);
                const float trailDist = max(-along - halfL * 0.25f, 0.0f);
                const float wakeActive = smoothstep(-0.35f * halfL, 0.25f * halfL, -along - halfL * 0.20f) *
                    (1.0f - smoothstep(halfL * 1.1f, reach, trailDist));
                const float armOffset = halfW * 0.78f + trailDist * 0.354f;
                const float armWidth = 0.32f + 0.08f * trailDist + 0.14f * halfW;
                const float vArms = (1.0f - smoothstep(0.08f, armWidth, abs(across - armOffset))) * wakeActive;
                const float sternDist = max(-along - halfL * 0.65f, 0.0f);
                const float propWash = (1.0f - smoothstep(halfW * 0.25f, halfW * 0.95f + 0.18f * sternDist, across)) *
                    smoothstep(halfL * 0.45f, halfL * 0.85f, -along) *
                    (1.0f - smoothstep(halfL * 0.9f, reach * 0.95f, sternDist));
                const float wFresh = saturate((bowBand * 0.95f + vArms * 0.72f + propWash * 0.45f) * effStr * (0.45f + 0.55f * wakeBreak));
                const float wOld = saturate((bowBand * 0.65f + vArms * 0.82f + propWash * 0.88f) * effStr * (0.40f + 0.60f * wakeBreak));
                fresh = max(fresh, wFresh);
                old = max(old, wOld);
                // 3D wake height excitation: positive bow ridge, hull trough, and radiating Kelvin V-arm crests.
                const float hullMask = (1.0f - smoothstep(halfW * 0.45f, halfW * 1.05f, across)) *
                    (1.0f - smoothstep(halfL * 0.45f, halfL * 0.90f, abs(along)));
                const float kelvinOsc = cos(trailDist * 2.1f - abs(across - armOffset) * 3.0f);
                const float wakeMoveScale = smoothstep(0.05f, 0.45f, speed);
                const float wakeDrive = (bowBand * 0.34f - hullMask * 0.18f + vArms * (0.22f * kelvinOsc)) *
                    (effStr * (0.25f + 0.75f * wakeMoveScale));
                wakeH = clamp(wakeH + wakeDrive * wakeRate, -0.45f, 0.45f);
            }
            else
            {
                // Keep subtle 3D concentric ripples around swimmers/waders, with zero wake foam for avatars.
                const float d = length(rel);
                const float spd01 = saturate((speed - 0.10f) / 1.8f);
                const float rippleSrc = (1.0f - smoothstep(0.10f, 0.58f, d)) * (0.35f + 0.65f * spd01);
                wakeH = clamp(wakeH + rippleSrc * (0.095f * wakeRate) * str * sin(uWindAndTime.z * 7.5f), -0.45f, 0.45f);
            }
        }
    }
    uNewFoam[dtid] = float4(fresh, old, nearMap ? wakeH : 0.0f, nearMap ? wakeHPrev : 0.0f);

    // The height of the water where the camera is, so that the sound goes under when the waves do
    if (nearMap && dtid.x == 256u && dtid.y == 256u)
    {
        if (wavesActive > 0.5f)
        {
            const float2 camera = uTileOffset2.zw;
            const float fade = firedodoOceanDepthFade(oceanDepthAt(camera), uSwellAndHeight.z);
            float2 from = camera;
            float3 moved = float3(0.0f, 0.0f, 0.0f);
            [loop]
            for (uint j = 0u; j < 6u; ++j)
            {
                moved = oceanMoveAt(from) * fade;
                from = camera - moved.xy;
            }
            uCamWaveHeight[0] = float4(moved.z, camera.x, camera.y, 1.0f);
        }
        else
        {
            uCamWaveHeight[0] = float4(0.0f, uTileOffset2.z, uTileOffset2.w, 1.0f);
        }
    }
}
)" R"(
// ----------------------------------------------------------------------------
// The spray that a hard wind tears off the crests. It is born where a crest breaks right now and blows ahead of it:
// veils of mist, and drops close to the camera.
// ----------------------------------------------------------------------------
struct SprayDrop
{
    float3 at;     // xy = in the region, z = above the resting water (m)
    float  age;    // (s)
    float3 speed;  // (m/s)
    float  life;   // (s), 0 = not in the air
    float  size;   // (m)
    float  seed;
    float  seen;   // 0 = behind a wave
    float  mist;   // 1 = a veil of mist, 0 = drops
};

RWStructuredBuffer<SprayDrop> uSpray : register(u2);

float sprayRandom(inout uint state)
{
    state = state * 747796405u + 2891336453u;
    const uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return float(((word >> 22u) ^ word) >> 8u) * (1.0f / 16777216.0f);
}

// How high the surface is over a place that does not move with the waves (m)
float sprayWaveHeight(float2 worldXY, float fade)
{
    if (uSwellAndHeight.z <= 0.02f)
    {
        return 0.0f;
    }
    float2 rest = worldXY - oceanMoveAt(worldXY).xy * fade;
    rest = worldXY - oceanMoveAt(rest).xy * fade;
    return oceanMoveAt(rest).z * fade;
}
)") + std::string(R"(
[numthreads(64, 1, 1)]
void CSOceanSpray(uint3 id : SV_DispatchThreadID)
{
    static const float kFromTheEnd[4] = {2.5f, 6.0f, 12.0f, 22.0f}; // of the way to the camera (m)
    const float dt = uSprayStep.z;
    const float2 camera = uTileOffset2.zw;
    uint dice = id.x * 9781u + uSprayDice * 6271u;
    sprayRandom(dice);

    SprayDrop d = uSpray[id.x];
    d.age += dt;
    d.at.xy += uSprayStep.xy;
    const bool old = uFoamSpan.z < 0.5f && d.life > 0.0f && d.age >= 0.0f && d.age < d.life && distance(d.at.xy, camera) < 140.0f;
    if (!old)
    {
        d = (SprayDrop)0;
        if (id.x < 4096u)
        {
            const uint tries = (id.x < uSprayDrops) ? min(uint(dt * 360.0f + sprayRandom(dice)), 16u) : 0u;
            [loop]
            for (uint i = 0u; i < tries && d.life <= 0.0f; ++i)
            {
                float2 way;
                sincos(6.2831853f * sprayRandom(dice), way.x, way.y);
                const float away = 90.0f * pow(sprayRandom(dice) + 1e-6f, 0.6f);
                const float2 rest = camera + way * away;
                const float fade = firedodoOceanDepthFade(oceanDepthAt(rest), uSwellAndHeight.z);
                const float breaks = oceanBreaking(rest, rest + uFoamPlace.xy - uFoamMiddle.xy) * smoothstep(0.35f, 1.0f, fade);
                if (sprayRandom(dice) < breaks)
                {
                    const float3 moved = oceanMoveAt(rest) * fade;
                    d.mist = (away < 35.0f && sprayRandom(dice) < 0.35f) ? 0.0f : 1.0f;
                    d.life = (d.mist > 0.5f) ? lerp(0.9f, 2.2f, sprayRandom(dice)) : lerp(0.5f, 1.2f, sprayRandom(dice));
                    d.size = (d.mist > 0.5f) ? lerp(0.7f, 1.7f, sprayRandom(dice)) : lerp(0.35f, 0.9f, sprayRandom(dice));
                    d.seed = sprayRandom(dice);
                    d.at = float3(rest + moved.xy, moved.z + 0.12f * d.size);
                    // It leaves the crest at the speed of the crest.
                    d.speed.xy = uWindAndTime.xy * (9.81f / uSpectrum.x) + float2(-uWindAndTime.y, uWindAndTime.x) * (1.6f * sprayRandom(dice) - 0.8f);
                    d.speed.z = (d.mist > 0.5f) ? lerp(0.3f, 1.4f, sprayRandom(dice)) : lerp(1.0f, 3.2f, sprayRandom(dice));
                }
            }
        }
        else if (uWakeCount > 0u)
        {
            // Dedicated boat bow spray, wave-landing slam splash, and small swimmer splash droplets (slots 4096..5119).
            const uint wi = min(uint(sprayRandom(dice) * float(uWakeCount)), uWakeCount - 1u);
            const WaterWakeStamp w = gWakeStamps[wi];
            const float2 p0 = w.p0p1.xy;
            const float2 p1 = w.p0p1.zw;
            const float depthM = oceanDepthAt(p1);
            if (depthM > 0.04f)
            {
                const float2 fwd = w.dirSpeedKind.xy;
                const float2 right = float2(-fwd.y, fwd.x);
                const float speed = w.dirSpeedKind.z;
                const float isBoat = w.dirSpeedKind.w;
                const float halfW = max(w.sizeStrength.x, 0.25f);
                const float halfL = max(w.sizeStrength.y, 0.25f);
                const float str = saturate(w.sizeStrength.z);
                const float impactCpu = saturate(w.sizeStrength.w);
                const float dtScale = min(dt * 60.0f, 2.0f);
                if (isBoat > 0.5f)
                {
                    const float2 bowXY = p1 + fwd * (halfL * 0.78f);
                    const float2 bowPrevXY = p0 + fwd * (halfL * 0.78f);
                    const float bowFade = (uSwellAndHeight.z > 0.02f) ? firedodoOceanDepthFade(oceanDepthAt(bowXY), uSwellAndHeight.z) : 1.0f;
                    const float hBowNow = sprayWaveHeight(bowXY, bowFade);
                    const float hBowPrev = sprayWaveHeight(bowPrevXY, bowFade);
                    const float waveScale = saturate(uSwellAndHeight.z / 0.85f);
                    const float waveHit = saturate((hBowNow - hBowPrev) * 8.0f + max(hBowNow, 0.0f) * 1.4f);
                    const float speed01 = saturate((speed - 2.2f) / 7.5f);
                    const float slam = saturate(impactCpu * (0.45f + 0.55f * saturate(speed / 3.0f)) + waveHit * waveScale * speed01 * 0.95f);
                    const float bowSprayChance = saturate(speed01 * (0.28f + 0.62f * waveScale) + slam * 0.85f) * str;
                    if (sprayRandom(dice) < clamp(bowSprayChance * 0.022f, 0.0f, 0.055f) * dtScale)
                    {
                        const float sideSign = (sprayRandom(dice) < 0.5f) ? -1.0f : 1.0f;
                        const float fracBack = sprayRandom(dice) * lerp(0.35f, 0.65f, slam);
                        const float fwdOffset = halfL * (1.06f - fracBack * 0.55f) + 0.35f;
                        const float sideOffset = halfW * lerp(0.95f, 1.38f, fracBack) + 0.45f;
                        const float2 spawnXY = p1 + fwd * fwdOffset + right * (sideSign * sideOffset);
                        const float rnd = sprayRandom(dice);
                        d.mist = (rnd < lerp(0.30f, 0.44f, slam)) ? 1.0f : 0.0f;
                        d.life = (d.mist > 0.5f) ? lerp(0.48f, 1.15f, sprayRandom(dice)) : lerp(0.34f, 0.72f + 0.22f * slam, sprayRandom(dice));
                        d.size = (d.mist > 0.5f) ? lerp(0.32f, 0.68f + 0.38f * slam, sprayRandom(dice)) : lerp(0.15f, 0.34f + 0.20f * slam, sprayRandom(dice));
                        d.seed = sprayRandom(dice);
                        d.at = float3(spawnXY, max(hBowNow, 0.0f) + 0.10f + slam * 0.14f);
                        const float outSpeed = lerp(2.8f, 6.2f, speed01) + slam * lerp(1.6f, 3.8f, sprayRandom(dice));
                        const float upSpeed = (d.mist > 0.5f)
                            ? (lerp(0.45f, 1.35f, speed01) + slam * lerp(0.45f, 1.35f, sprayRandom(dice)))
                            : (lerp(1.05f, 2.55f, speed01) + slam * lerp(1.05f, 2.25f, sprayRandom(dice)));
                        const float fwdInherit = speed * (0.48f + 0.28f * sprayRandom(dice));
                        d.speed = float3(fwd * fwdInherit + right * (sideSign * outSpeed), upSpeed);
                    }
                }
                else
                {
                    const float spd01 = saturate((speed - 0.15f) / 1.9f);
                    const float swimmerChance = saturate(0.18f * spd01 + impactCpu * 0.90f) * str;
                    if (sprayRandom(dice) < swimmerChance * 0.008f * dtScale)
                    {
                        float2 way;
                        sincos(6.2831853f * sprayRandom(dice), way.x, way.y);
                        const float r = lerp(0.18f, 0.50f, sprayRandom(dice));
                        const float2 spawnXY = p1 + way * r;
                        const float swFade = (uSwellAndHeight.z > 0.02f) ? firedodoOceanDepthFade(oceanDepthAt(spawnXY), uSwellAndHeight.z) : 1.0f;
                        const float hSwim = sprayWaveHeight(spawnXY, swFade);
                        d.mist = (sprayRandom(dice) < 0.14f) ? 1.0f : 0.0f;
                        d.life = (d.mist > 0.5f) ? lerp(0.22f, 0.45f, sprayRandom(dice)) : lerp(0.16f, 0.34f, sprayRandom(dice));
                        d.size = (d.mist > 0.5f) ? lerp(0.12f, 0.24f + 0.12f * impactCpu, sprayRandom(dice)) : lerp(0.06f, 0.15f + 0.08f * impactCpu, sprayRandom(dice));
                        d.seed = sprayRandom(dice);
                        d.at = float3(spawnXY, max(hSwim, 0.0f) + 0.03f);
                        const float outSpeed = lerp(0.35f, 0.85f, spd01) + impactCpu * 0.85f;
                        const float upSpeed = lerp(0.42f, 0.95f, spd01) + impactCpu * 0.85f;
                        d.speed = float3(way * outSpeed + fwd * (speed * 0.18f), upSpeed);
                    }
                }
            }
        }
    }
    if (d.life > 0.0f)
    {
        const float fade = (uSwellAndHeight.z > 0.02f)
            ? firedodoOceanDepthFade(oceanDepthAt(d.at.xy), uSwellAndHeight.z)
            : 1.0f;
        if (old)
        {
            // The wind takes the mist along at once, the drops are too heavy for that.
            const float2 wind = uWindAndTime.xy * (uSprayStep.w * (0.8f + 0.4f * d.seed));
            const float follow = 1.0f - exp(-dt / ((d.mist > 0.5f) ? 0.35f : 1.8f));
            d.speed.xy += (wind - d.speed.xy) * follow;
            d.speed.z = (d.mist > 0.5f) ? d.speed.z * (1.0f - follow) : d.speed.z - 9.81f * dt;
            d.at += d.speed * dt;
            const float surface = sprayWaveHeight(d.at.xy, fade);
            if (d.mist > 0.5f)
            {
                d.size += 0.9f * dt;
                d.at.z += max(surface + 0.2f * d.size - d.at.z, 0.0f) * (1.0f - exp(-dt * 12.0f));
            }
            else if (d.at.z < surface)
            {
                d.life = 0.0f;
            }
        }
        // The waves are not in the depth of the picture, so the way to the camera is looked at here.
        const float3 eye = float3(camera, uCameraHeight);
        const float3 there = d.at + float3(0.0f, 0.0f, 0.3f * d.size) - eye;
        const float away = max(length(there.xy), 0.1f);
        float seen = smoothstep(-0.05f, 0.05f, uCameraHeight - uCamWaveHeight[0].x);
        [loop]
        for (uint k = 0u; k < 8u; ++k)
        {
            const float fromEnd = kFromTheEnd[k & 3u] / away;
            const float part = (k < 4u) ? fromEnd : 1.0f - fromEnd;
            if (fromEnd < 0.95f)
            {
                const float3 between = eye + there * part;
                seen = min(seen, smoothstep(-0.15f, 0.10f, between.z - sprayWaveHeight(between.xy, fade)));
            }
        }
        d.seen = old ? lerp(d.seen, seen, 1.0f - exp(-dt * 10.0f)) : seen;
    }
    uSpray[id.x] = d;
}
)");
        return kOceanFoamSimHlsl.c_str();
    }

    const char* firedodoGetNativeWaterSprayHlsl() noexcept
    {
        static const char* const kOceanSprayHlsl = R"(
// ============================================================================
// Firedodo Native D3D12 — draws the spray over the sea that CSOceanSpray has moved on.
// It goes into the finished linear picture at its full size, like the rain, so nothing smears it out afterwards.
// ============================================================================

struct SprayDrop // the same as in CSOceanSpray
{
    float3 at;
    float  age;
    float3 speed;
    float  life;
    float  size;
    float  seed;
    float  seen;
    float  mist;
};

cbuffer SprayDrawConstants : register(b0)
{
    row_major float4x4 uViewProj; // for places counted from the camera
    float4 uCameraAndWater;       // xyz = camera in the region, w = height of the resting water
    float4 uLightAndFog;          // rgb = light on the spray (linear), w = how much the fog of the weather takes (1/m)
    float4 uPicture;              // xy = 1 / size of the picture, zw: distance = w / (depth - z)
    float4 uRoofs;                // xyz = middle and top of the roof map, w = its height, 0 = no map
};

Texture2D<float>            tRoofs      : register(t0);
Texture2D<float>            tSceneDepth : register(t1);
StructuredBuffer<SprayDrop> tSpray      : register(t2);
SamplerState                sPoint      : register(s0);

struct SprayCorner
{
    float4 at                   : SV_Position;
    float2 uv                   : TEXCOORD0; // -1..1, x along its way
    nointerpolation float4 look : TEXCOORD1; // x = how thick, y = seed, z = 1 = mist, w = age [0..1]
    nointerpolation float height : TEXCOORD2; // half of it (m)
};

// Whole numbers, so that two squares of the noise always agree about the corner that they share
float sprayHash(int2 cell)
{
    uint h = uint(cell.x) * 0x9E3779B1u ^ uint(cell.y) * 0x85EBCA77u;
    h = (h ^ (h >> 15u)) * 0x2C1B3C6Du;
    h = (h ^ (h >> 12u)) * 0x297A2D39u;
    return float((h ^ (h >> 15u)) >> 8u) * (1.0f / 16777216.0f);
}

float sprayNoise(float2 p)
{
    const int2 i = int2(floor(p));
    const float2 f = frac(p);
    const float2 u = f * f * (3.0f - 2.0f * f);
    return lerp(lerp(sprayHash(i), sprayHash(i + int2(1, 0)), u.x), lerp(sprayHash(i + int2(0, 1)), sprayHash(i + int2(1, 1)), u.x), u.y);
}

SprayCorner VSOceanSpray(uint corner : SV_VertexID, uint drop : SV_InstanceID)
{
    static const float2 kCorners[6] = {
        float2(-1.0f, -1.0f), float2(1.0f, -1.0f), float2(1.0f, 1.0f),
        float2(-1.0f, -1.0f), float2(1.0f, 1.0f), float2(-1.0f, 1.0f)};
    SprayCorner o = (SprayCorner)0;
    o.at = float4(2.0f, 2.0f, 2.0f, 1.0f); // outside the picture
    const SprayDrop d = tSpray[drop];
    const float3 at = float3(d.at.xy, d.at.z + uCameraAndWater.w) - uCameraAndWater.xyz;
    const float away = length(at);
    if (d.life <= 0.0f || d.seen < 0.01f || away < 0.5f)
    {
        return o;
    }
    if (uRoofs.w > 1.0f)
    {
        const float2 uv = float2(d.at.x - uRoofs.x, uRoofs.y - d.at.y) * (1.0f / 64.0f) + 0.5f;
        const float depth = tRoofs.SampleLevel(sPoint, uv, 0.0f);
        if (all(saturate(uv) == uv) && depth < 0.9995f && uRoofs.z - depth * uRoofs.w > d.at.z + uCameraAndWater.w + 0.6f)
        {
            return o;
        }
    }
    const bool mist = d.mist > 0.5f;
    const float age = saturate(d.age / d.life);
    const float3 view = at / away;
    // Drawn out along its way through the air, as far as it is seen from the side
    float3 along = d.speed - view * dot(d.speed, view);
    const float side = length(along);
    along = (side > 0.2f) ? along / side : normalize(cross(view, float3(0.0f, 0.0f, 1.0f)) + float3(1e-4f, 0.0f, 0.0f));
    float3 up = normalize(cross(view, along));
    up = (up.z < 0.0f) ? -up : up;
    const float height = 0.5f * d.size;
    const float width = height * (1.0f + (mist ? 0.9f : 0.4f) * saturate(side * 0.1f));
    const float2 uv = kCorners[corner];
    o.at = mul(uViewProj, float4(at + along * (uv.x * width) + up * (uv.y * height), 1.0f));
    o.uv = uv;
    o.look.x = d.seen * exp(-uLightAndFog.w * away) * smoothstep(0.6f, 2.5f, away)
             * (mist ? 0.55f * smoothstep(0.0f, 0.10f, age) * (1.0f - age) * (1.0f - age) : 0.9f * smoothstep(1.0f, 0.7f, age));
    o.look.yzw = float3(d.seed, d.mist, age);
    o.height = height;
    return o;
}

float4 PSOceanSpray(SprayCorner i) : SV_Target0
{
    const float2 p = i.uv;
    const float pixel = max(length(ddx(p)), length(ddy(p)));
    const float depth = tSceneDepth.SampleLevel(sPoint, i.at.xy * uPicture.xy, 0.0f) - uPicture.z;
    const float behind = uPicture.w / ((abs(depth) < 1e-7f) ? 1e-7f * sign(uPicture.w) : depth) - i.at.w;
    float thick = saturate(behind / (0.5f * i.height));
    if (i.look.z > 0.5f)
    {
        // Mist, torn to shreds by the wind
        const float body = saturate(1.0f - dot(p, p));
        const float2 at = float2(p.x * 1.7f - i.look.w * 1.5f, p.y * 2.3f) + i.look.y * float2(371.0f, 173.0f);
        const float shreds = 0.50f * sprayNoise(at * 1.6f) + 0.30f * sprayNoise(at * 3.9f + 5.0f) + 0.20f * sprayNoise(at * 9.1f + 11.0f);
        thick *= body * sqrt(body) * smoothstep(0.32f, 0.72f, shreds);
    }
    else
    {
        float dots = 0.0f;
        [unroll]
        for (uint k = 0u; k < 9u; ++k)
        {
            const int2 cell = int2(int(k) * 3, int(i.look.y * 65536.0f));
            const float2 middle = (float2(sprayHash(cell), sprayHash(cell + int2(1, 0))) * 2.0f - 1.0f) * lerp(0.3f, 0.92f, i.look.w);
            const float own = lerp(0.012f, 0.040f, sprayHash(cell + int2(2, 0)));
            const float drawn = max(own, 0.8f * pixel);
            const float2 off = (p - middle) * float2(0.35f, 1.0f) / drawn; // short strokes, because it flies
            dots += exp(-1.4f * dot(off, off)) * (own * own) / (drawn * drawn);
        }
        thick *= saturate(dots);
    }
    const float alpha = saturate(thick * i.look.x);
    if (alpha < 0.003f)
    {
        discard;
    }
    return float4(uLightAndFog.rgb, alpha);
}
)";
        return kOceanSprayHlsl;
    }

    namespace
    {
        constexpr U32 kFftDim = 256u;
        constexpr U32 kFftCascades = 3u;
        constexpr U32 kFftAtlasSlices = 6u;
        constexpr U32 kFftAtlasMips = 5u; // 256, 128, 64, 32, 16
        constexpr U32 kFoamSimDim = static_cast<U32>(kOceanFoamTexels);
        constexpr U32 kFoamMaps = 2u; // near and far
        constexpr U32 kSprayDropBytes = 48u; // SprayDrop in the shaders
        constexpr U32 kWakeSprayDrops = 1024u; // dedicated boat/swimmer splash slots after storm kOceanSprayDrops
        constexpr U32 kTotalSprayDrops = kOceanSprayDrops + kWakeSprayDrops;
        float sWakeSprayLeftSec = 0.0f;

        struct WaterSprayDrawConstantsCpu
        {
            std::array<float, 16> viewProj{};
            std::array<float, 4> cameraAndWater{};
            std::array<float, 4> lightAndFog{};
            std::array<float, 4> picture{};
            std::array<float, 4> roofs{};
        };
        static_assert(sizeof(WaterSprayDrawConstantsCpu) == 128u);

        struct PublishedOceanCamWaveState
        {
            std::atomic<U32> seq{0u};
            float dispZ = 0.0f;
            float originX = 0.0f;
            float originY = 0.0f;
            bool valid = false;
        };
        PublishedOceanCamWaveState gPublishedOceanCamWave{};

        void publishOceanCamWaveLocked(float dispZ, float originX, float originY, bool valid) noexcept
        {
            const U32 s0 = gPublishedOceanCamWave.seq.load(std::memory_order_relaxed);
            gPublishedOceanCamWave.seq.store(s0 + 1u, std::memory_order_release);
            gPublishedOceanCamWave.dispZ = dispZ;
            gPublishedOceanCamWave.originX = originX;
            gPublishedOceanCamWave.originY = originY;
            gPublishedOceanCamWave.valid = valid;
            gPublishedOceanCamWave.seq.store(s0 + 2u, std::memory_order_release);
        }

        void harvestOceanCamWaveReadbackSlot(DirectNativeNextGenState& ng, U32 rbSlot) noexcept
        {
            if (rbSlot >= 3u || !ng.waterOceanCamHeightReadbackValid[rbSlot] || !ng.waterOceanCamHeightReadback[rbSlot])
            {
                return;
            }
            const D3D12_RANGE readRange{0u, 16u};
            void* mapped = nullptr;
            if (SUCCEEDED(ng.waterOceanCamHeightReadback[rbSlot]->Map(0u, &readRange, &mapped)) && mapped)
            {
                float vals[4] = {};
                std::memcpy(vals, mapped, sizeof(vals));
                const D3D12_RANGE writeNone{0u, 0u};
                ng.waterOceanCamHeightReadback[rbSlot]->Unmap(0u, &writeNone);
                if (vals[3] > 0.5f && std::isfinite(vals[0]) && std::isfinite(vals[1]) && std::isfinite(vals[2]))
                {
                    publishOceanCamWaveLocked(std::clamp(vals[0], -3.0f, 3.0f), vals[1], vals[2], true);
                }
            }
            ng.waterOceanCamHeightReadbackValid[rbSlot] = false;
        }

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
                srvDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
                srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                srvDesc.Texture2DArray.MostDetailedMip = 0u;
                srvDesc.Texture2DArray.MipLevels = 1u;
                srvDesc.Texture2DArray.FirstArraySlice = 0u;
                srvDesc.Texture2DArray.ArraySize = kFoamMaps;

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
            ng.waterOceanCbUpload[0] && ng.waterOceanCbUpload[1] && ng.waterOceanCbUpload[2] &&
            ng.waterWakeStampsUpload[0] && ng.waterWakeStampsUpload[1] && ng.waterWakeStampsUpload[2] &&
            ng.waterOceanCamHeightStatsD3D12 &&
            ng.waterOceanCamHeightReadback[0] && ng.waterOceanCamHeightReadback[1] && ng.waterOceanCamHeightReadback[2])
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
            !createTex2DArrayDefault(dev, kFoamSimDim, kFoamMaps, 1u, DXGI_FORMAT_R16G16B16A16_FLOAT,
                kSrvAll, L"Firedodo_WaterFoamSim0", &ng.waterFoamSimD3D12[0]) ||
            !createTex2DArrayDefault(dev, kFoamSimDim, kFoamMaps, 1u, DXGI_FORMAT_R16G16B16A16_FLOAT,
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
                cbDesc.Width = sizeof(OceanSimConstants);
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
            if (!ng.waterWakeStampsUpload[i])
            {
                D3D12_HEAP_PROPERTIES upHeap = {};
                upHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
                upHeap.CreationNodeMask = 1u;
                upHeap.VisibleNodeMask = 1u;
                D3D12_RESOURCE_DESC wkDesc = {};
                wkDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                wkDesc.Width = kDirectNativeMaxWaterWakeStamps * sizeof(WaterWakeStampCpu48);
                wkDesc.Height = 1u;
                wkDesc.DepthOrArraySize = 1u;
                wkDesc.MipLevels = 1u;
                wkDesc.Format = DXGI_FORMAT_UNKNOWN;
                wkDesc.SampleDesc.Count = 1u;
                wkDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                if (FAILED(dev->CreateCommittedResource(
                        &upHeap, D3D12_HEAP_FLAG_NONE, &wkDesc,
                        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                        IID_PPV_ARGS(&ng.waterWakeStampsUpload[i]))) ||
                    !ng.waterWakeStampsUpload[i])
                {
                    ng.waterOceanSimInitFailed = true;
                    return false;
                }
                const D3D12_RANGE readNone{0u, 0u};
                if (FAILED(ng.waterWakeStampsUpload[i]->Map(0u, &readNone, &ng.waterWakeStampsMapped[i])) ||
                    !ng.waterWakeStampsMapped[i])
                {
                    ng.waterOceanSimInitFailed = true;
                    return false;
                }
            }
        }

        if (!ng.waterOceanCamHeightStatsD3D12)
        {
            D3D12_HEAP_PROPERTIES defHeap = {};
            defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
            defHeap.CreationNodeMask = 1u;
            defHeap.VisibleNodeMask = 1u;
            D3D12_RESOURCE_DESC statDesc = {};
            statDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            statDesc.Width = 16u;
            statDesc.Height = 1u;
            statDesc.DepthOrArraySize = 1u;
            statDesc.MipLevels = 1u;
            statDesc.Format = DXGI_FORMAT_UNKNOWN;
            statDesc.SampleDesc.Count = 1u;
            statDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            statDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            if (FAILED(dev->CreateCommittedResource(
                    &defHeap, D3D12_HEAP_FLAG_NONE, &statDesc,
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr,
                    IID_PPV_ARGS(&ng.waterOceanCamHeightStatsD3D12))) ||
                !ng.waterOceanCamHeightStatsD3D12)
            {
                ng.waterOceanSimInitFailed = true;
                return false;
            }
            (void)ng.waterOceanCamHeightStatsD3D12->SetName(L"Firedodo_WaterOceanCamHeightStats");
        }
        for (U32 i = 0u; i < 3u; ++i)
        {
            if (!ng.waterOceanCamHeightReadback[i])
            {
                D3D12_HEAP_PROPERTIES rbHeap = {};
                rbHeap.Type = D3D12_HEAP_TYPE_READBACK;
                rbHeap.CreationNodeMask = 1u;
                rbHeap.VisibleNodeMask = 1u;
                D3D12_RESOURCE_DESC rbDesc = {};
                rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                rbDesc.Width = 16u;
                rbDesc.Height = 1u;
                rbDesc.DepthOrArraySize = 1u;
                rbDesc.MipLevels = 1u;
                rbDesc.Format = DXGI_FORMAT_UNKNOWN;
                rbDesc.SampleDesc.Count = 1u;
                rbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                if (FAILED(dev->CreateCommittedResource(
                        &rbHeap, D3D12_HEAP_FLAG_NONE, &rbDesc,
                        D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                        IID_PPV_ARGS(&ng.waterOceanCamHeightReadback[i]))) ||
                    !ng.waterOceanCamHeightReadback[i])
                {
                    ng.waterOceanSimInitFailed = true;
                    return false;
                }
                (void)ng.waterOceanCamHeightReadback[i]->SetName(L"Firedodo_WaterOceanCamHeightReadback");
                ng.waterOceanCamHeightReadbackValid[i] = false;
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

            D3D12_ROOT_PARAMETER params[6] = {};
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

            params[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV; // the spray
            params[4].Descriptor.ShaderRegister = 2u;
            params[4].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[5].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV; // boat & swimmer wake stamps
            params[5].Descriptor.ShaderRegister = 3u;
            params[5].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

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
            rsDesc.NumParameters = 6u;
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

        return ensurePassPipelines(ng.waterOceanSimInitFailed, [&]() noexcept {
            const char* fftHlsl = firedodoGetNativeWaterOceanFftHlsl();
            const char* foamHlsl = firedodoGetNativeWaterFoamSimHlsl();
            bool all = true;
            const auto make = [&](const char* tag, const char* hlsl, const char* entry, ID3D12PipelineState*& pso) noexcept {
                all &= compileAndCreateSm50ComputePsoLocked(dev, ng.waterOceanSimRootSig, tag, hlsl, entry, pso);
            };
            make("water_ocean_fft_init_cs_v5", fftHlsl, "CSOceanInitSpectrum", ng.waterFftInitPso);
            make("water_ocean_fft_time_cs_v5", fftHlsl, "CSOceanTimeSpectrum", ng.waterFftTimePso);
            make("water_ocean_fft_horiz_cs_v5", fftHlsl, "CSOceanFftHorizontal", ng.waterFftHorizPso);
            make("water_ocean_fft_vert_cs_v5", fftHlsl, "CSOceanFftVerticalAssemble", ng.waterFftVertAssemblePso);
            make("water_ocean_fft_mip_cs_v5", fftHlsl, "CSOceanMipDownsample", ng.waterFftMipDownPso);
            make("water_ocean_foam_sim_cs_v13", foamHlsl, "CSOceanFoamSim", ng.waterFoamSimPso);
            return all;
        });
    }

    namespace
    {
        // Only needed once there is a storm. The sea does well without it.
        bool ensureWaterSprayResourcesLocked(ID3D12Device* dev, DirectNativeNextGenState& ng) noexcept
        {
            if (ng.waterSprayInitFailed || !ng.waterOceanSimRootSig)
            {
                return false;
            }
            if (ng.waterSpraySimPso && ng.waterSprayD3D12)
            {
                return true;
            }
            if (!ensurePassPipelines(ng.waterSprayInitFailed, [&]() noexcept {
                    return compileAndCreateSm50ComputePsoLocked(
                        dev, ng.waterOceanSimRootSig, "water_ocean_spray_cs_v4", firedodoGetNativeWaterFoamSimHlsl(),
                        "CSOceanSpray", ng.waterSpraySimPso);
                }))
            {
                return false;
            }
            ng.waterSprayInitFailed = true;
            if (!ng.waterSprayD3D12)
            {
                D3D12_HEAP_PROPERTIES heap = {};
                heap.Type = D3D12_HEAP_TYPE_DEFAULT;
                heap.CreationNodeMask = 1u;
                heap.VisibleNodeMask = 1u;
                D3D12_RESOURCE_DESC desc = {};
                desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                desc.Width = static_cast<UINT64>(kTotalSprayDrops) * kSprayDropBytes;
                desc.Height = 1u;
                desc.DepthOrArraySize = 1u;
                desc.MipLevels = 1u;
                desc.Format = DXGI_FORMAT_UNKNOWN;
                desc.SampleDesc.Count = 1u;
                desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
                if (FAILED(dev->CreateCommittedResource(
                        &heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COMMON, nullptr,
                        IID_PPV_ARGS(&ng.waterSprayD3D12))) ||
                    !ng.waterSprayD3D12)
                {
                    return false;
                }
                (void)ng.waterSprayD3D12->SetName(L"Firedodo_WaterSpray");
            }
            ng.waterSprayInitFailed = false;
            return true;
        }

        bool ensureWaterSprayDrawPipelinesLocked(ID3D12Device* dev, DirectNativeNextGenState& ng) noexcept
        {
            if (ng.waterSprayInitFailed)
            {
                return false;
            }
            if (ng.waterSprayDrawRootSig && ng.waterSprayDrawPsoRgba16 && ng.waterSprayDrawPsoR11)
            {
                return true;
            }
            if (!ng.waterSprayDrawRootSig)
            {
                ng.waterSprayInitFailed = true;
                D3D12_DESCRIPTOR_RANGE maps = {};
                maps.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
                maps.NumDescriptors = 2u; // t0 = roofs, t1 = depth of the picture

                D3D12_ROOT_PARAMETER params[3] = {};
                params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
                params[0].Constants.Num32BitValues = static_cast<UINT>(sizeof(WaterSprayDrawConstantsCpu) / 4u);
                params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
                params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                params[1].DescriptorTable.NumDescriptorRanges = 1u;
                params[1].DescriptorTable.pDescriptorRanges = &maps;
                params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
                params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
                params[2].Descriptor.ShaderRegister = 2u; // t2 = the spray
                params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;

                D3D12_STATIC_SAMPLER_DESC point = {};
                point.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
                point.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                point.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                point.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                point.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
                point.MaxLOD = D3D12_FLOAT32_MAX;
                point.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
                rsDesc.NumParameters = 3u;
                rsDesc.pParameters = params;
                rsDesc.NumStaticSamplers = 1u;
                rsDesc.pStaticSamplers = &point;

                ID3DBlob* sigBlob = nullptr;
                ID3DBlob* errBlob = nullptr;
                const HRESULT serHr = D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
                if (errBlob) errBlob->Release();
                if (FAILED(serHr) || !sigBlob)
                {
                    if (sigBlob) sigBlob->Release();
                    return false;
                }
                const HRESULT rsHr = dev->CreateRootSignature(
                    0u, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), IID_PPV_ARGS(&ng.waterSprayDrawRootSig));
                sigBlob->Release();
                if (FAILED(rsHr) || !ng.waterSprayDrawRootSig)
                {
                    return false;
                }
                (void)ng.waterSprayDrawRootSig->SetName(L"Firedodo_WaterSprayDrawRootSig");
                ng.waterSprayInitFailed = false;
            }

            return ensurePassPipelines(ng.waterSprayInitFailed, [&]() noexcept {
                std::vector<std::uint8_t> vsBytes;
                std::vector<std::uint8_t> psBytes;
                const char* hlsl = firedodoGetNativeWaterSprayHlsl();
                const bool vs = compileDirectNativeHlslCached("water_ocean_spray_vs_v1", hlsl, "VSOceanSpray", "vs_5_0", vsBytes);
                const bool ps = compileDirectNativeHlslCached("water_ocean_spray_ps_v1", hlsl, "PSOceanSpray", "ps_5_0", psBytes);
                if (!vs || !ps)
                {
                    return false;
                }
                D3D12_GRAPHICS_PIPELINE_STATE_DESC desc = {};
                desc.pRootSignature = ng.waterSprayDrawRootSig;
                desc.VS = {vsBytes.data(), vsBytes.size()};
                desc.PS = {psBytes.data(), psBytes.size()};
                desc.SampleMask = UINT_MAX;
                desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
                desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                desc.RasterizerState.DepthClipEnable = TRUE;
                // Alpha of the picture says what glows, so it is left alone.
                auto& rt0 = desc.BlendState.RenderTarget[0];
                rt0.BlendEnable = TRUE;
                rt0.SrcBlend = D3D12_BLEND_SRC_ALPHA;
                rt0.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
                rt0.BlendOp = D3D12_BLEND_OP_ADD;
                rt0.SrcBlendAlpha = D3D12_BLEND_ZERO;
                rt0.DestBlendAlpha = D3D12_BLEND_ONE;
                rt0.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                rt0.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_RED | D3D12_COLOR_WRITE_ENABLE_GREEN | D3D12_COLOR_WRITE_ENABLE_BLUE;
                desc.NumRenderTargets = 1u;
                desc.DSVFormat = DXGI_FORMAT_UNKNOWN;
                desc.SampleDesc.Count = 1u;
                desc.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
                if (!ng.waterSprayDrawPsoRgba16)
                {
                    (void)firedodoLoadOrCreateGraphicsPso(dev, L"Firedodo_WaterSpray_RGBA16F_v1", desc, &ng.waterSprayDrawPsoRgba16);
                }
                desc.RTVFormats[0] = DXGI_FORMAT_R11G11B10_FLOAT;
                if (!ng.waterSprayDrawPsoR11)
                {
                    (void)firedodoLoadOrCreateGraphicsPso(dev, L"Firedodo_WaterSpray_R11G11B10F_v1", desc, &ng.waterSprayDrawPsoR11);
                }
                return ng.waterSprayDrawPsoRgba16 && ng.waterSprayDrawPsoR11;
            });
        }
    } // namespace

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

        const firedodo_weather::FiredodoWeatherFrameSnapshot& weather = ctx.weatherSnap;
        const bool runFftWaves = weather.waterWaveStrength > 1e-3f;
        const bool runWakes = weather.hasWaterWakes();
        if (!weather.hasEnhancedWater() || (!runFftWaves && !runWakes))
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

        // The spectrum is only worked out again when the sea has changed or turned by more than half a degree.
        const bool turned =
            weather.seaDirXY[0] * ctx.ng.waterSeaDrawnDir[0] + weather.seaDirXY[1] * ctx.ng.waterSeaDrawnDir[1] < 0.99996f;
        const bool newSea = !(weather.sea == ctx.ng.waterSeaDrawn);
        const bool needInitSpec = !ctx.ng.waterFftH0Valid || newSea || turned;
        if (!ctx.ng.waterFftH0Valid || newSea)
        {
            ctx.ng.waterSeaSpectrum = firedodo_weather::computeSeaSpectrum(weather.sea);
            ctx.ng.waterSeaDrawn = weather.sea;
        }
        if (needInitSpec)
        {
            ctx.ng.waterSeaDrawnDir = weather.seaDirXY;
        }

        OceanSimInput in{};
        in.sea = weather.sea;
        in.spectrum = ctx.ng.waterSeaSpectrum;
        in.windDir = ctx.ng.waterSeaDrawnDir;
        in.windMs = weather.seaWindMs;
        in.timeSec = std::isfinite(weather.waterWavePhaseTimeSec) ? weather.waterWavePhaseTimeSec : 0.0f;
        in.camera = {ctx.camOrigin[0], ctx.camOrigin[1]};
        in.regionOrigin = {static_cast<U32>(ctx.regionHandle >> 32u), static_cast<U32>(ctx.regionHandle & 0xFFFFFFFFull)};
        in.waterZ = ctx.primaryWaterHeightZ;
        in.shoreFoam = weather.waterShoreFoamStrength;
        in.land = ctx.landPlaces;
        // V2: Preserve persistent ocean foam across unrelated weather/fog/cloud/schedule UI edits;
        // only reset foam history on first initialization or teleport.
        in.forgetFoam = !ctx.ng.waterFoamSimValid || ctx.worldTeleported;
        ctx.ng.waterOceanLastResetSerial = weather.historyResetSerial;
        const OceanSimConstants cb = stepOceanSim(ctx.ng.waterFoamTrack, in, ctx.ng.waterFoamView);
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
            fSrv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            fSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
            fSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            fSrv.Texture2DArray.MipLevels = 1u;
            fSrv.Texture2DArray.ArraySize = kFoamMaps;
            dev->CreateShaderResourceView(ctx.ng.waterFoamSimD3D12[readIdx], &fSrv, cpuAt(9u));
        }
        makeArrSrv(ctx.ng.waterFftAtlasD3D12, kFftAtlasSlices, 0u, kFftAtlasMips, 10u);
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC tSrv = {};
            tSrv.Format = DXGI_FORMAT_R32_FLOAT;
            tSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
            tSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            tSrv.Texture2DArray.MipLevels = 1u;
            tSrv.Texture2DArray.ArraySize = static_cast<UINT>(kSeaLandSpanM.size());
            ID3D12Resource* terrainRes = ctx.ng.boundWaterLandD3D12;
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
            fUav.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            fUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
            fUav.Texture2DArray.ArraySize = kFoamMaps;
            dev->CreateUnorderedAccessView(ctx.ng.waterFoamSimD3D12[writeIdx], nullptr, &fUav, cpuAt(24u));

            D3D12_UNORDERED_ACCESS_VIEW_DESC hUav = {};
            hUav.Format = DXGI_FORMAT_UNKNOWN;
            hUav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
            hUav.Buffer.FirstElement = 0u;
            hUav.Buffer.NumElements = 1u;
            hUav.Buffer.StructureByteStride = 16u;
            dev->CreateUnorderedAccessView(ctx.ng.waterOceanCamHeightStatsD3D12, nullptr, &hUav, cpuAt(25u));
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

        // Pass 1: the waves at the start of the clock (only when FFT waves are active and the sea changed)
        if (runFftWaves && needInitSpec)
        {
            pushTransition(ctx.ng.waterFftH0D3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, kSrvCs, kUav);
            ctx.cmdList->SetPipelineState(ctx.ng.waterFftInitPso);
            ctx.cmdList->SetComputeRootDescriptorTable(2u, gpuAt(9u));
            ctx.cmdList->SetComputeRootDescriptorTable(3u, gpuAt(14u));
            ctx.cmdList->Dispatch(kFftDim / 8u, kFftDim / 8u, kFftCascades);
            pushTransition(ctx.ng.waterFftH0D3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, kUav, kSrvCs);
            ctx.ng.waterFftH0Valid = true;
        }

        if (runFftWaves)
        {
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

        // Pass 4: Shared-Memory 256-Point Vertical IFFT -> Atlas Mip 0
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
        }

        // Upload active boat & swimmer wake stamps (0 when disabled or on another region)
        U32 wakeCount = 0u;
        if (runWakes && ctx.ng.waterWakeStampsMapped[slot])
        {
            auto& mb = waterWakeMailbox();
            std::lock_guard<std::mutex> lk(mb.mtx);
            if (mb.count > 0u && mb.regionHandle == ctx.regionHandle)
            {
                wakeCount = std::min(mb.count, kDirectNativeMaxWaterWakeStamps);
                std::memcpy(ctx.ng.waterWakeStampsMapped[slot], mb.stamps.data(), wakeCount * sizeof(WaterWakeStampCpu48));
            }
        }

        // Pass 6: the foam in its two maps + the height of the water at the camera
        harvestOceanCamWaveReadbackSlot(ctx.ng, slot);
        pushTransition(ctx.ng.waterFoamSimD3D12[writeIdx], D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, kSrvAll, kUav);
        ctx.cmdList->SetPipelineState(ctx.ng.waterFoamSimPso);
        const U32 foamWakeConsts[4] = {0u, 0u, 0u, wakeCount};
        ctx.cmdList->SetComputeRoot32BitConstants(1u, 4u, foamWakeConsts, 0u);
        ctx.cmdList->SetComputeRootDescriptorTable(2u, gpuAt(9u));
        ctx.cmdList->SetComputeRootDescriptorTable(3u, gpuAt(24u));
        ctx.cmdList->SetComputeRootShaderResourceView(5u, ctx.ng.waterWakeStampsUpload[slot]->GetGPUVirtualAddress());
        ctx.cmdList->Dispatch(kFoamSimDim / 8u, kFoamSimDim / 8u, kFoamMaps);
        pushTransition(ctx.ng.waterFoamSimD3D12[writeIdx], D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, kUav, kSrvAll);

        // Pass 7: storm crest spray + boat bow spray / wave-slam splash / swimmer splash droplets
        if (in.forgetFoam)
        {
            sWakeSprayLeftSec = 0.0f;
        }
        else if (runWakes && wakeCount > 0u)
        {
            sWakeSprayLeftSec = 2.4f;
        }
        else
        {
            sWakeSprayLeftSec = std::max(0.0f, sWakeSprayLeftSec - std::max(cb.sprayStep[2], 0.0f));
        }
        const bool runStormSpray = runFftWaves && ctx.surfaceMoves && ctx.ng.waterFoamView.sprayInAir;
        const bool runWakeSpray = runWakes && (wakeCount > 0u || sWakeSprayLeftSec > 0.0f);
        if ((runStormSpray || runWakeSpray) && ensureWaterSprayResourcesLocked(dev, ctx.ng))
        {
            D3D12_RESOURCE_BARRIER camHeightReady = {};
            camHeightReady.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
            camHeightReady.UAV.pResource = ctx.ng.waterOceanCamHeightStatsD3D12;
            ctx.cmdList->ResourceBarrier(1u, &camHeightReady);
            ++ctx.perf.resourceBarrierCalls;
            pushTransition(ctx.ng.waterSprayD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, kSrvCs, kUav);
            const float cameraHeight = ctx.camOrigin[2] - ctx.primaryWaterHeightZ;
            U32 sprayConsts[4] = {
                runStormSpray ? ctx.ng.waterFoamView.sprayDrops : 0u,
                ctx.ng.waterSprayDice++,
                0u,
                runWakes ? wakeCount : 0u};
            std::memcpy(&sprayConsts[2], &cameraHeight, sizeof(cameraHeight));
            ctx.cmdList->SetPipelineState(ctx.ng.waterSpraySimPso);
            ctx.cmdList->SetComputeRoot32BitConstants(1u, 4u, sprayConsts, 0u);
            ctx.cmdList->SetComputeRootUnorderedAccessView(4u, ctx.ng.waterSprayD3D12->GetGPUVirtualAddress());
            ctx.cmdList->SetComputeRootShaderResourceView(5u, ctx.ng.waterWakeStampsUpload[slot]->GetGPUVirtualAddress());
            ctx.cmdList->Dispatch(kTotalSprayDrops / 64u, 1u, 1u);
            pushTransition(ctx.ng.waterSprayD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, kUav, kSrvCs);
            ctx.ng.waterSprayThisFrame = true;
        }

        if (!ctx.surfaceMoves)
        {
            publishOceanCamWaveLocked(0.0f, 0.0f, 0.0f, false);
        }
        else if (ctx.ng.waterOceanCamHeightStatsD3D12 && ctx.ng.waterOceanCamHeightReadback[slot])
        {
            pushTransition(ctx.ng.waterOceanCamHeightStatsD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, kUav, D3D12_RESOURCE_STATE_COPY_SOURCE);
            ctx.cmdList->CopyBufferRegion(
                ctx.ng.waterOceanCamHeightReadback[slot], 0u,
                ctx.ng.waterOceanCamHeightStatsD3D12, 0u, 16u);
            ctx.ng.waterOceanCamHeightReadbackValid[slot] = true;
            pushTransition(ctx.ng.waterOceanCamHeightStatsD3D12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_COPY_SOURCE, kUav);
        }

        syncOceanUnifiedSrvsLocked(ctx.st, ctx.ng, ctx.ng.waterFoamSimD3D12[writeIdx], ctx.frameSlot);

        ctx.ng.waterFoamSimWriteIdx = 1u - writeIdx;
        ctx.ng.waterFftAtlasValid = true;
        ctx.ng.waterFoamSimValid = true;
        return true;
    }

    bool prepareDirectNativeWaterSprayLocked(
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng) noexcept
    {
        return ng.waterSprayThisFrame && ng.waterSprayD3D12 && st.directPresentDevice &&
            ensureWaterSprayDrawPipelinesLocked(st.directPresentDevice, ng);
    }

    void recordDirectNativeWaterSprayLocked(const DirectNativeWaterSprayContext& ctx) noexcept
    {
        const std::array<float, 16>& m = ctx.viewProj;
        const float ahead = m[12] * m[12] + m[13] * m[13] + m[14] * m[14];
        const float depthAtRest = (m[8] * m[12] + m[9] * m[13] + m[10] * m[14]) / std::max(ahead, 1.0e-6f);
        WaterSprayDrawConstantsCpu cb{};
        cb.viewProj = m;
        cb.cameraAndWater = {ctx.camOrigin[0], ctx.camOrigin[1], ctx.camOrigin[2], ctx.waterHeightZ};
        cb.lightAndFog = {ctx.light[0], ctx.light[1], ctx.light[2], std::max(ctx.fogExtinction, 0.0f)};
        cb.picture = {
            1.0f / static_cast<float>(std::max(ctx.targetWidth, 1u)),
            1.0f / static_cast<float>(std::max(ctx.targetHeight, 1u)),
            depthAtRest,
            m[11] - depthAtRest * m[15]};
        cb.roofs = ctx.roofs;
        ctx.cmdList->SetGraphicsRootSignature(ctx.ng.waterSprayDrawRootSig);
        ctx.cmdList->SetPipelineState(
            (ctx.targetRtvFormat == DXGI_FORMAT_R11G11B10_FLOAT) ? ctx.ng.waterSprayDrawPsoR11 : ctx.ng.waterSprayDrawPsoRgba16);
        ctx.cmdList->SetGraphicsRoot32BitConstants(0u, static_cast<UINT>(sizeof(cb) / 4u), &cb, 0u);
        ctx.cmdList->SetGraphicsRootDescriptorTable(1u, ctx.roofsAndDepth);
        ctx.cmdList->SetGraphicsRootShaderResourceView(2u, ctx.ng.waterSprayD3D12->GetGPUVirtualAddress());
        ctx.cmdList->DrawInstanced(6u, kTotalSprayDrops, 0u, 0u);
        ++ctx.perf.drawInstancedCount;
        ++ctx.perf.psoSwitchCount;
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
        rel(ng.waterSpraySimPso);
        rel(ng.waterSprayDrawPsoRgba16);
        rel(ng.waterSprayDrawPsoR11);
        rel(ng.waterSprayDrawRootSig);
        rel(ng.waterSprayD3D12);
        ng.waterSprayInitFailed = false;
        ng.waterSprayThisFrame = false;
        sWakeSprayLeftSec = 0.0f;
        rel(ng.waterOceanSimRootSig);
        rel(ng.waterFftH0D3D12);
        rel(ng.waterFftSpecAD3D12);
        rel(ng.waterFftSpecBD3D12);
        rel(ng.waterFftTempAD3D12);
        rel(ng.waterFftTempBD3D12);
        rel(ng.waterFftAtlasD3D12);
        rel(ng.waterFoamSimD3D12[0]);
        rel(ng.waterFoamSimD3D12[1]);
        rel(ng.waterOceanCamHeightStatsD3D12);
        for (U32 i = 0u; i < 3u; ++i)
        {
            rel(ng.waterOceanCamHeightReadback[i]);
            ng.waterOceanCamHeightReadbackValid[i] = false;
        }
        publishOceanCamWaveLocked(0.0f, 0.0f, 0.0f, false);
        for (U32 i = 0u; i < 3u; ++i)
        {
            if (ng.waterOceanCbUpload[i])
            {
                ng.waterOceanCbUpload[i]->Unmap(0u, nullptr);
                ng.waterOceanCbUpload[i]->Release();
                ng.waterOceanCbUpload[i] = nullptr;
            }
            ng.waterOceanCbMapped[i] = nullptr;
            if (ng.waterWakeStampsUpload[i])
            {
                ng.waterWakeStampsUpload[i]->Unmap(0u, nullptr);
                ng.waterWakeStampsUpload[i]->Release();
                ng.waterWakeStampsUpload[i] = nullptr;
            }
            ng.waterWakeStampsMapped[i] = nullptr;
        }
        ng.waterOceanSimInitFailed = false;
        ng.waterFftH0Valid = false;
        ng.waterFftAtlasValid = false;
        ng.waterFoamSimValid = false;
        ng.waterFoamSimWriteIdx = 0u;
        ng.waterFoamTrack = {};
        ng.waterOceanLastResetSerial = 0u;
        ng.lastBoundWaterFftAtlas = nullptr;
        ng.lastBoundWaterFftAtlasHeap = nullptr;
        ng.lastBoundWaterFoamSim = nullptr;
        ng.lastBoundWaterFoamSimHeap = nullptr;
    }

    bool firedodoTryReadPublishedOceanWaveHeight(
        float camX,
        float camY,
        float& outWaveDispZ) noexcept
    {
        for (int attempt = 0; attempt < 3; ++attempt)
        {
            const U32 s0 = gPublishedOceanCamWave.seq.load(std::memory_order_acquire);
            if ((s0 & 1u) != 0u)
            {
                continue;
            }
            const bool valid = gPublishedOceanCamWave.valid;
            const float dispZ = gPublishedOceanCamWave.dispZ;
            const float ox = gPublishedOceanCamWave.originX;
            const float oy = gPublishedOceanCamWave.originY;
            const U32 s1 = gPublishedOceanCamWave.seq.load(std::memory_order_acquire);
            if (s0 != s1)
            {
                continue;
            }
            if (!valid || !std::isfinite(dispZ))
            {
                return false;
            }
            const float dx = camX - ox;
            const float dy = camY - oy;
            if ((dx * dx + dy * dy) > (4.0f * 4.0f))
            {
                return false;
            }
            outWaveDispZ = dispZ;
            return true;
        }
        return false;
    }
} // namespace firedodo_d3d12_cutover
