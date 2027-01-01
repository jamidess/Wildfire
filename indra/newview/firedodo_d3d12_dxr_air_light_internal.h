// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_dxr_air_light_internal.h
 * @brief Traced light in the air in front of the camera, for surfaces one can see through.
 *
 * Path tracing works out the light on solid surfaces only. Clothes with alpha, make-up, hair, glass and smoke
 * are drawn before that light exists and in many layers, so they cannot get a ray per pixel. They look their
 * light up in this grid instead: CSDxrAirLightMain fills it in frame N, and firedodoReadAirLight in
 * firedodo_d3d12_shaders_lit_classic.cpp reads it in frame N + 1. The volumetric fog comes last in a frame and reads
 * what frame N has filled in (vfReadAir in firedodo_d3d12_shaders_post.cpp).
 *
 * The grid lies in the view of the camera. Its cells grow with the distance, about 13 % of it per step.
 * test_wildfire_air_light.py fails when the numbers here and in the two shaders differ.
 */

#pragma once

#include <array>
#include <cstdint>

struct ID3D12Resource;

namespace firedodo_dxr_air_light
{
    inline constexpr std::uint32_t kCellsX = 64u;
    inline constexpr std::uint32_t kCellsY = 36u;
    inline constexpr std::uint32_t kCellsZ = 48u;
    // Each cell keeps ten values, one per page along z.
    inline constexpr std::uint32_t kPages = 10u;
    inline constexpr std::uint32_t kTextureDepth = kCellsZ * kPages;
    inline constexpr std::uint32_t kGroupSize = 4u;
    // What a cell knows belongs to a place. After a longer jump of the camera it starts over.
    inline constexpr float kMaxCameraStepM = 5.0f;

    inline constexpr std::uint64_t gridBytes() noexcept
    {
        return static_cast<std::uint64_t>(kCellsX) * kCellsY * kTextureDepth * 8ull; // R16G16B16A16_FLOAT
    }

    // The view a grid was filled in: clip x, y and w of a place that is given relative to the camera.
    struct View
    {
        std::array<std::array<float, 4>, 3> rows{};
        std::array<float, 3> cameraPos{};
    };

    // viewProj is row-major and works on camera-relative places.
    inline View makeView(const float (&viewProj)[16], float camX, float camY, float camZ) noexcept
    {
        View v;
        for (int c = 0; c < 4; ++c)
        {
            v.rows[0][c] = viewProj[c];
            v.rows[1][c] = viewProj[4 + c];
            v.rows[2][c] = viewProj[12 + c];
        }
        v.cameraPos = {camX, camY, camZ};
        return v;
    }

    // The same view for places that are given relative to where the camera is now.
    inline std::array<std::array<float, 4>, 3> rowsForCamera(
        const View& v, float camX, float camY, float camZ) noexcept
    {
        const float dx = camX - v.cameraPos[0];
        const float dy = camY - v.cameraPos[1];
        const float dz = camZ - v.cameraPos[2];
        auto rows = v.rows;
        for (auto& r : rows)
        {
            r[3] += r[0] * dx + r[1] * dy + r[2] * dz;
        }
        return rows;
    }

    inline bool cameraStayedNear(const View& v, float camX, float camY, float camZ) noexcept
    {
        const float dx = camX - v.cameraPos[0];
        const float dy = camY - v.cameraPos[1];
        const float dz = camZ - v.cameraPos[2];
        return (dx * dx + dy * dy + dz * dz) <= kMaxCameraStepM * kMaxCameraStepM;
    }

    // Goes last in the ray tracing text. It uses the helpers of the direct view, so both get the same light.
    inline const char* firedodoGetDxrAirLightHlsl() noexcept
    {
        return R"(
#ifndef FIREDODO_DXR_ENABLE_SER
// Fills the grid of light in the air. Each cell shoots a few rays per frame from a random place inside it and
// keeps an average over about half a second.
static const uint kAirRays = 4u;
static const float kAirNewShare = 0.045f;

float dxrAirDepthAt(float place)
{
    return kAirNear * pow(kAirFar / kAirNear, place);
}

// Places along the line of sight through uv, relative to the camera, are this times their depth.
float3 dxrAirLineOfSight(float2 uv)
{
    const float3 p = unprojectDxrPoint(float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f), 0.5f) - uDxrCameraOriginAndRoughCut.xyz;
    return p / max(dot(uDxrViewProj[3], float4(p, 1.0f)), 1e-6f);
}

void dxrAirAdd(inout float4 sums[3], float3 dir, float3 light)
{
    const float4 shape = float4(1.0f, dir);
    sums[0] += shape * light.r;
    sums[1] += shape * light.g;
    sums[2] += shape * light.b;
}

// How much closer together the rays lie along dir than rays that go everywhere alike. Their light counts for as
// much less.
float dxrAirCrowd(DxrAirGuide g, float3 dir)
{
    return (1.0f - g.share) + g.share * (g.power + 1.0f) * pow(saturate(0.5f + 0.5f * dot(dir, g.dir)), g.power);
}

// The light that comes to pos along dir, by the rules of the bounce in dxrTracePixelBody.
// hitBack: the ray met the back of a surface. leastForAvatar: brightness an avatar gets from there at least.
// darkSteps: how dark it is where the ray ends.
float3 dxrAirLightAlongRay(
    float3 pos,
    float3 dir,
    uint2 seed,
    uint sampleIdx,
    float3 sunDir,
    float maxShadowDist,
    uint maxSteps,
    float skyOpen,
    SamplerState sClamp,
    float ambientLuma,
    out bool hitBack,
    out float leastForAvatar,
    out float darkSteps)
{
    hitBack = false;
    leastForAvatar = 0.0f;
    darkSteps = 0.0f;
    const float3 sunRad = max(uDxrIndirectParams.yzw, float3(0.0f, 0.0f, 0.0f));
    RayDesc ray;
    ray.Origin = pos;
    ray.Direction = dir;
    ray.TMin = 0.005f;
    ray.TMax = min(maxShadowDist, 32.0f);
    uint instId, primIdx;
    float hitT;
    float2 bary;
    float3x4 o2w;
    const float alphaRnd = dxrSampleOwenSobol2D(seed, sampleIdx, 43u).x;
    if (!dxrTraceShadedHit(ray, FIREDODO_RAY_FLAG_SEC_OMM, 0x01u, maxSteps, alphaRnd, instId, primIdx, hitT, bary, o2w))
    {
        if (uDxrWaterParams.y > 0.5f && pos.z > (uDxrWaterParams.x + 0.02f) && dir.z < -0.02f)
        {
            const float waterT = (uDxrWaterParams.x - pos.z) / dir.z;
            if (waterT > 0.05f && waterT < ray.TMax)
            {
                const float3 waterRad = max(uDxrWaterFogColor.rgb, float3(0.008f, 0.03f, 0.05f)) *
                    (sunRad * (max(sunDir.z, 0.0f) * 0.65f) + float3(0.06f, 0.09f, 0.12f));
                return min(waterRad, float3(1.5f, 1.5f, 1.5f));
            }
        }
        return dxrEvalSkyEnvironmentIrradiance(dir, sClamp, 2.5f);
    }

    const float3 hitPos = pos + dir * hitT;
    float3 hitN;
    float hitRough, metalScale;
    float3 emTexRgb;
    float4 albedo = sampleDxrHitAlbedoAndNormal(
        instId, primIdx, bary, o2w, clamp(log2(max(1.0f, hitT * 2.5f)), 1.0f, 6.0f), hitN, hitRough, metalScale, emTexRgb);
    if (dot(hitN, dir) > 0.0f)
    {
        hitN = -hitN;
        hitBack = true;
    }
    dxrApplyWeatherSurface(instId, hitPos, hitN, albedo.rgb, hitRough, metalScale);
    float4 extras = float4(0.0f, 0.0f, 0.0f, 0.0f);
    if ((uDxrFlags.z & 1u) != 0u && instId < uInstanceCount)
    {
        StructuredBuffer<float4> gHitExtras = ResourceDescriptorHeap[uSrvHeapFrameBase + 8231u];
        extras = gHitExtras[resolveDxrHitMetaIndex(instId, primIdx)];
    }
    const bool selfLit = dxrHitIsSelfLit(instId, primIdx);
    const bool restirGiActive = (uDxrRadCacheParams.z & 512u) != 0u;
    const float3 emRaw = max(extras.xyz, 0.0f) * emTexRgb;
    const float emPeak = max(emRaw.r, max(emRaw.g, emRaw.b));
    const float emMaxPeak = restirGiActive ? 1.8f : 0.75f;
    float3 authSent = emRaw * ((emPeak > emMaxPeak) ? (emMaxPeak / emPeak) : 1.0f);
    if (uDxrWaterParams.w > 0.5f && emPeak > 1e-4f)
    {
        authSent *= dxrGlowShareLeftForBounce(hitPos, pos, hitT);
    }
    const float3 selfSent = selfLit ? dxrSelfLitRadiance(albedo.rgb) : float3(0.0f, 0.0f, 0.0f);
    const float3 sentOut = authSent + selfSent;
    float3 light = float3(0.0f, 0.0f, 0.0f);
    float3 reaching = float3(0.0f, 0.0f, 0.0f);
    if (!selfLit)
    {
        const float3 diffuse = max(albedo.rgb, 0.0f) * (1.0f - saturate(extras.w * metalScale) * 0.85f);
        if (dot(diffuse, diffuse) > 1e-4f)
        {
            reaching = evaluateDxrPunctualLightsAtHit(hitPos, hitN, 24u, seed, sampleIdx, 3u) * 0.85f;
            const float sunNdotL = dot(hitN, sunDir);
            if (sunNdotL > 0.0f && max(sunRad.r, max(sunRad.g, sunRad.b)) > 1e-4f)
            {
                reaching += sunRad * (sunNdotL * dxrSunReaches(
                    hitPos + hitN * max(0.015f, 0.003f * hitT), sunDir, maxShadowDist, maxSteps, false));
            }
            // More bounces: what the light cache has learned (NRC or 24 MB Spatial Radiance Cache),
            // and until then the same as in the bounce.
            const bool nrcCacheOn = (uDxrMultiBounceParams.x > 0.5f) &&
                ((uDxrRadCacheParams.z & 132u) == 132u) && (uDxrRadCacheParams.x > 0u);
            const bool radCacheOn = !nrcCacheOn && (uDxrMultiBounceParams.x > 0.5f) &&
                ((uDxrRadCacheParams.z & 6u) == 6u) && (uDxrRadCacheParams.x > 0u);
            float learned = 0.0f;
            float3 learnedLight = float3(0.0f, 0.0f, 0.0f);
            if (nrcCacheOn)
            {
                learned = saturate(float(uDxrRadCacheParams.y) * (1.0f / 16.0f));
                if (learned > 0.0f)
                {
                    learnedLight = dxrNrcInfer(hitPos, hitN, false);
                }
            }
            else if (radCacheOn)
            {
                const float4 rcCell = dxrRadCacheLookup(hitPos, hitN, uDxrCameraOriginAndRoughCut.xyz);
                learned = saturate(rcCell.a * 0.25f);
                if (learned > 0.0f)
                {
                    learnedLight = max(rcCell.rgb - reaching, float3(0.0f, 0.0f, 0.0f));
                }
            }
            float3 later = float3(0.0f, 0.0f, 0.0f);
            if (learned < 1.0f)
            {
                // With the room light the grid feeds on itself. The cap on the colour keeps that from growing without end.
                const float brightest = max(diffuse.r, max(diffuse.g, diffuse.b));
                const float cap = (uDxrHitLight.z > 0.0f) ? min(1.0f, 0.82f / brightest) : 1.0f;
                later += dxrLaterLight(hitPos, hitN, pos, sClamp) * ((1.0f - learned) * cap);
            }
            if (learned > 0.0f)
            {
                later += learnedLight * learned;
            }
            reaching += later * clamp(uDxrMultiBounceParams.w, 0.0f, 1.5f);
            light = diffuse * reaching;
        }
    }
    darkSteps = dxrDarkSteps(reaching + sentOut, ambientLuma);
    light += authSent * (restirGiActive ? 1.0f : dxrGlowReachFade(hitT)) + selfSent * dxrGlowReachFade(hitT);
    const float3 lw = float3(0.2126f, 0.7152f, 0.0722f);
    const float luma = dot(light, lw);
    light *= (luma > 3.5f) ? (3.5f / luma) : 1.0f;

    const bool ownBody = (instId < uInstanceCount) && (gInstanceMeta[instId].vbArenaKind == 2u) && (hitT < 0.55f);
    leastForAvatar = dot(dxrEvalSkyEnvironmentIrradiance(normalize(dir + float3(0.0f, 0.0f, 0.45f)), sClamp, 2.2f), lw) *
        dxrAvatarFillShare(ownBody, skyOpen);
    return light;
}
)" R"(
// The light of one lamp at a place in the air, with nothing in its way. False when the lamp does not reach there.
bool dxrAirLampLight(DxrGpuPunctualLight lamp, float3 posCamRel, out float3 toLampDir, out float lampDist, out float3 light)
{
    const float3 toLamp = lamp.posCamRelAndRadius.xyz - posCamRel;
    const float distSq = dot(toLamp, toLamp);
    const float rad = lamp.posCamRelAndRadius.w;
    const uint lampCode = uint(max(lamp.projParams.w, 0.0f) + 0.5f);
    toLampDir = toLamp * rsqrt(max(distSq, 1e-6f));
    lampDist = sqrt(distSq);
    light = float3(0.0f, 0.0f, 0.0f);
    // Bits 1 and 2: the lamp has a shadow map of its own, which see-through surfaces read directly.
    if (rad <= 1e-4f || distSq >= rad * rad || (lampCode & 6u) != 0u)
    {
        return false;
    }
    const float dNorm = saturate(lampDist / rad);
    const float win = saturate(1.0f - dNorm * dNorm * dNorm * dNorm);
    const float fall = clamp(lamp.colorLinearAndFalloff.w, 0.0f, 4.0f);
    const float baseA = 1.0f - saturate((dNorm + fall) * rcp(1.0f + fall));
    float strength = (baseA * baseA) * (win * win) * 2.0f;
    const float4 spot = lamp.spotDirAndCosCutoff;
    if ((lampCode & 1u) != 0u)
    {
        const float4 clip = mul(lamp.worldCamRelToProjUvClip, float4(posCamRel, 1.0f));
        if (clip.w <= 1e-5f || dot(-toLampDir, normalize(spot.xyz)) <= 0.0f)
        {
            return false;
        }
        const float2 uv = clip.xy * rcp(clip.w);
        const float2 border = min(uv, 1.0f - uv);
        strength *= smoothstep(0.0f, 0.025f, min(border.x, border.y));
    }
    else if (spot.w > -0.99f)
    {
        strength *= smoothstep(spot.w, min(1.0f, spot.w + max(0.02f, (1.0f - spot.w) * 0.25f)), dot(-toLampDir, normalize(spot.xyz)));
    }
    light = max(lamp.colorLinearAndFalloff.rgb, 0.0f) * strength;
    return dot(light, float3(0.2126f, 0.7152f, 0.0722f)) > 1e-6f;
}

struct DxrAirLamp
{
    float3 light;
    float luma;
    float3 dir;
    float dist;
    float clearance;
};

float3 dxrAirLampThrough(DxrAirLamp lamp, float3 pos)
{
    return (lamp.luma > 0.0f)
        ? (lamp.light * traceDxrPunctualShadowVis(pos, lamp.dir, lamp.dist, lamp.clearance, 8u, float2(0.5f, 0.5f), 0.0f, true))
        : float3(0.0f, 0.0f, 0.0f);
}

// The two strongest lamps get a shadow ray each, and all the others share one.
void dxrAirAddLamps(float3 pos, uint rng, inout float4 through[3], inout float4 unblocked[3])
{
    StructuredBuffer<DxrGpuPunctualLight> gLamps = ResourceDescriptorHeap[uSrvHeapFrameBase + 8212u];
    uint bufCount, bufStride;
    gLamps.GetDimensions(bufCount, bufStride);
    const uint lampCount = min(bufCount, min(uint(uDxrRestirParams0.x + 0.5f), 512u));
    if (lampCount == 0u)
    {
        return;
    }
    const float3 posCamRel = pos - uDxrCameraOriginAndRoughCut.xyz;
    uint first = 0u;
    uint count = min(lampCount, 128u);
    const bool clustered = (uDxrFlags.z & 8u) != 0u;
    StructuredBuffer<uint> gLampList = ResourceDescriptorHeap[uSrvHeapFrameBase + 8234u];
    if (clustered)
    {
        const float4 clip = mul(uDxrViewProj, float4(posCamRel, 1.0f));
        const float2 uv = 0.5f + 0.5f * float2(clip.x, -clip.y) / max(clip.w, 1e-4f);
        const float near = clamp(uDxrRestirParams0.z, 0.05f, 16.0f);
        const float far = max(uDxrRestirParams0.w, 512.0f);
        const float place = saturate(log2(max(clip.w, near) / near) / max(log2(far / near), 1e-4f));
        const uint3 c = min(uint3(saturate(uv) * float2(16.0f, 9.0f), place * 24.0f), uint3(15u, 8u, 23u));
        StructuredBuffer<uint2> gLampGrid = ResourceDescriptorHeap[uSrvHeapFrameBase + 8233u];
        const uint2 entry = gLampGrid[(c.z * 9u + c.y) * 16u + c.x];
        first = entry.x;
        count = min(entry.y, 128u);
    }
    DxrAirLamp best = (DxrAirLamp)0;
    DxrAirLamp second = (DxrAirLamp)0;
    DxrAirLamp other = (DxrAirLamp)0;
    float otherSum = 0.0f;
    [loop]
    for (uint i = 0u; i < count; ++i)
    {
        const uint li = clustered ? gLampList[first + i] : i;
        if (li >= lampCount)
        {
            continue;
        }
        const DxrGpuPunctualLight src = gLamps[li];
        DxrAirLamp lamp;
        if (!dxrAirLampLight(src, posCamRel, lamp.dir, lamp.dist, lamp.light))
        {
            continue;
        }
        lamp.luma = dot(lamp.light, float3(0.2126f, 0.7152f, 0.0722f));
        lamp.clearance = restirComputeEmitterClearance(src, lamp.dir, lamp.dist);
        dxrAirAdd(unblocked, lamp.dir, lamp.light * 0.25f);
        if (lamp.luma > second.luma)
        {
            DxrAirLamp dropped = second;
            if (lamp.luma > best.luma)
            {
                second = best;
                best = lamp;
            }
            else
            {
                second = lamp;
            }
            lamp = dropped;
        }
        if (lamp.luma > 0.0f)
        {
            otherSum += lamp.luma;
            if (restirRand01(rng) * otherSum < lamp.luma)
            {
                other = lamp;
            }
        }
    }
    dxrAirAdd(through, best.dir, dxrAirLampThrough(best, pos) * 0.25f);
    dxrAirAdd(through, second.dir, dxrAirLampThrough(second, pos) * 0.25f);
    if (other.luma > 0.0f)
    {
        dxrAirAdd(through, other.dir, dxrAirLampThrough(other, pos) * (0.25f * otherSum / other.luma));
    }
}

// The light of the stand-in lamps of glowing signs, as in CSRestirDiSpatialShadeMain but for one of them per frame.
void dxrAirAddGlowStandIns(float3 pos, float2 discXi, uint rng, SamplerState sClamp, inout float4 bounced[3])
{
    StructuredBuffer<DxrGpuEmissiveLight> gStandIns = ResourceDescriptorHeap[uSrvHeapFrameBase + 8197u];
    const uint count = min(uint(uDxrWaterParams.w + 0.5f), 32u);
    const float3 posCamRel = pos - uDxrCameraOriginAndRoughCut.xyz;
    float weightSum = 0.0f;
    float wonWeight = 0.0f;
    uint won = 0u;
    [loop]
    for (uint i = 0u; i < count; ++i)
    {
        const float3 toEm = gStandIns[i].posCamRelAndRadius.xyz - posCamRel;
        const float reach = max(gStandIns[i].posCamRelAndRadius.w, 1e-3f);
        const float distSq = dot(toEm, toEm);
        const float edge = saturate(1.0f - distSq / (reach * reach));
        const float weight = dot(max(gStandIns[i].colorAndClearance.rgb, 0.0f), float3(0.2126f, 0.7152f, 0.0722f)) *
            edge * edge / (1.0f + distSq * 1.15f);
        if (distSq <= 0.0025f || weight <= 1e-6f)
        {
            continue;
        }
        weightSum += weight;
        if (restirRand01(rng) * weightSum < weight)
        {
            wonWeight = weight;
            won = i;
        }
    }
    if (wonWeight <= 0.0f)
    {
        return;
    }
    const DxrGpuEmissiveLight em = gStandIns[won];
    const float3 toWon = em.posCamRelAndRadius.xyz - posCamRel;
    const float dist = length(toWon);
    const float3 dir = toWon / dist;
    float backoff;
    float3 light = dxrGlowStandInLight(em, dir, dist * dist, sClamp, backoff) * (0.35f * weightSum / wonWeight);
    if (dot(light, light) <= 1e-10f)
    {
        return;
    }
    light *= traceDxrPunctualShadowVis(
        pos, dir, dist, max(backoff, 0.08f), 8u, discXi, clamp(em.colorAndClearance.w * 0.25f, 0.05f, 0.28f), true);
    // The direct view squeezes the light of many signs, after the colour of the surface. A middle grey stands in here.
    const float knee = dxrGlowSoftKnee(uint(uDxrRestirParams0.x + 0.5f));
    light *= knee / (dot(light, float3(0.2126f, 0.7152f, 0.0722f)) * 0.5f + knee);
    dxrAirAdd(bounced, dir, light * 0.25f);
}
)" R"(
[numthreads(4, 4, 4)]
void CSDxrAirLightMain(uint3 cell : SV_DispatchThreadID)
{
    if (any(cell >= kAirCells))
    {
        return;
    }
    RWTexture3D<float4> gridOut = ResourceDescriptorHeap[uSrvHeapFrameBase + uint(uDxrAirLight.z + 0.5f)];
    SamplerState sClamp = SamplerDescriptorHeap[min(uSrvHeapFrameBase >> 15u, 2u) * 16u + 8u];
    const uint2 seed = uint2(cell.x + cell.z * kAirCells.x, cell.y);
    const uint frame = uDxrFlags.w;
    const float3 camPos = uDxrCameraOriginAndRoughCut.xyz;

    // What the old grid knew about the middle of this cell.
    float4 known[kAirPages];
    [unroll]
    for (uint kp = 0u; kp < kAirPages; ++kp)
    {
        known[kp] = float4(0.0f, 0.0f, 0.0f, 0.0f);
    }
    if (uDxrAirLight.x > 0.5f)
    {
        const float midDepth = dxrAirDepthAt((float(cell.z) + 0.5f) / float(kAirCells.z));
        const float4 mid = float4(dxrAirLineOfSight((float2(cell.xy) + 0.5f) / float2(kAirCells.xy)) * midDepth, 1.0f);
        const float oldDepth = dot(uDxrAirOldRow[2], mid);
        const float2 oldUv = 0.5f + 0.5f * float2(dot(uDxrAirOldRow[0], mid), -dot(uDxrAirOldRow[1], mid)) / max(oldDepth, 1e-4f);
        const float2 beyond = max(abs(oldUv - 0.5f) - 0.5f, 0.0f);
        if (oldDepth > 0.05f && all(beyond <= 0.3f))
        {
            Texture3D<float4> gridOld = ResourceDescriptorHeap[uSrvHeapFrameBase + uint(uDxrAirLight.y + 0.5f)];
            const float halfStep = 0.5f / float(kAirCells.z);
            const float place = clamp(dxrAirPlaceOf(oldDepth), halfStep, 1.0f - halfStep);
            // Light that has bounced differs little between neighbours. A cell takes what it knew about it from a
            // random place up to three-quarters of a cell away, which spreads the noise of few rays until it is gone.
            const float2 spread = ((dxrSampleOwenSobol2D(seed, frame, 46u) - 0.5f) * 1.5f) / float2(kAirCells.xy);
            // A cell that has just come into view starts from its neighbour at the edge, and soon learns better.
            const bool fresh = any(beyond > 0.0f);
            const float trust = gridOld.SampleLevel(sClamp, float3(oldUv + spread, (9.0f + place) / float(kAirPages)), 0.0f).x;
            const float carried = fresh ? min(1.0f, 0.25f / max(trust, 0.25f)) : 1.0f;
            [unroll]
            for (uint op = 0u; op < kAirPages; ++op)
            {
                // Shadows of lamps are too sharp for that.
                const bool isLamp = (op >= 3u && op < 9u);
                const float2 from = isLamp ? oldUv : (oldUv + spread);
                known[op] = gridOld.SampleLevel(sClamp, float3(from, (float(op) + place) / float(kAirPages)), 0.0f) *
                    ((fresh && isLamp) ? 0.0f : carried);
            }
        }
    }

    // A random place in the cell, in front of the solid surface behind it.
    const float2 uv = (float2(cell.xy) + dxrSampleOwenSobol2D(seed, frame, 40u)) / float2(kAirCells.xy);
    Texture2D<float> tDepth = ResourceDescriptorHeap[uSrvHeapFrameBase + ((uDepthSrvSlot != 0u) ? min(uDepthSrvSlot, 32767u) : 8201u)];
    uint depthW, depthH;
    tDepth.GetDimensions(depthW, depthH);
    const float rawDepth = tDepth.Load(int3(min(uint2(uv * float2(depthW, depthH)), uint2(depthW, depthH) - 1u), 0));
    const bool isSky = ((uDxrFlags.x & 1u) != 0u) ? (rawDepth <= 1e-6f) : (rawDepth >= 0.999999f);
    float nearEnd = (cell.z == 0u) ? 0.10f : dxrAirDepthAt(float(cell.z) / float(kAirCells.z));
    float farEnd = dxrAirDepthAt((float(cell.z) + 1.0f) / float(kAirCells.z));
    if (!isSky)
    {
        const float3 solid = unprojectDxrPoint(float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f), rawDepth) - camPos;
        const float solidDepth = dot(uDxrViewProj[3], float4(solid, 1.0f));
        farEnd = min(farEnd, solidDepth - max(0.02f, 0.006f * solidDepth));
    }

    float newShare = 0.0f;
    float4 bounced[3];
    float4 lampsThrough[3];
    float4 lampsAll[3];
    [unroll]
    for (uint zc = 0u; zc < 3u; ++zc)
    {
        bounced[zc] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        lampsThrough[zc] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        lampsAll[zc] = float4(0.0f, 0.0f, 0.0f, 0.0f);
    }
    float missing = 0.0f;
    float darkness = 0.0f;
    float openSky = 0.0f;
    if (farEnd > nearEnd)
    {
        const float depth = lerp(nearEnd, farEnd, dxrSampleOwenSobol2D(seed, frame, 41u).x);
        const float3 pos = camPos + dxrAirLineOfSight(uv) * depth;
        float3 sunDir = uDxrSunDirAndMaxDist.xyz;
        const float sunLenSq = dot(sunDir, sunDir);
        sunDir = (sunLenSq > 1e-8f) ? (sunDir * rsqrt(sunLenSq)) : float3(0.0f, 0.0f, 1.0f);
        const float maxShadowDist = (uDxrSunDirAndMaxDist.w > 0.1f) ? uDxrSunDirAndMaxDist.w : 256.0f;
        const uint stepCap = (uDxrFlags.x >> 24u) & 0xFFu;
        const uint maxSteps = (stepCap >= 4u) ? min(stepCap, 24u) : 6u;

        // A cell that knows little shoots more rays.
        const uint rays = (known[9].x > 0.3f) ? kAirRays : (kAirRays * 2u);
        const float rayShare = 1.0f / float(rays);
        const DxrAirGuide guide = dxrAirGuideFrom(known[0], known[1], known[2], known[9].x);
        const float turn = 6.2831853f * dxrSampleOwenSobol2D(seed, frame, 44u).x;
        // The fog has to know a roof with open sides from a room at night as well. What avatars get goes by the day.
        openSky = dxrSkyOpen(pos, float3(cos(turn), sin(turn), 0.0f), true);
        const float skyOpen = (dxrSunIsUp() || openSky > 0.9f) ? openSky : 0.0f;
        const float ambientLuma = dot(
            dxrRasterAmbient(float3(0.0f, 0.0f, 1.0f), sClamp) + dxrRasterAmbient(float3(0.0f, 0.0f, -1.0f), sClamp),
            float3(0.2126f, 0.7152f, 0.0722f)) * 0.5f;
        const float3 lwAir = float3(0.2126f, 0.7152f, 0.0722f);
        const bool hasSettledAir = (known[9].x > 0.12f);
        const float settledAirLuma = hasSettledAir
            ? max(dot(float3(known[0].x, known[1].x, known[2].x) / max(known[9].x, 1e-4f), lwAir), 0.0f)
            : 0.0f;
        // Soft firefly ceiling relative to settled cell luminance so a single random ray grazing a bright
        // monitor or LED strip never flashes a coarse 64x36 frustum cell grey on dark transparent glass.
        const float perRayLumaCap = hasSettledAir ? max(settledAirLuma * 4.0f + 0.16f, 0.35f) : 1.8f;
        float backs = 0.0f;
        [loop]
        for (uint r = 0u; r < rays; ++r)
        {
            const uint sampleIdx = frame * rays + r;
            const bool guided = guide.share > 0.0f && (r & 1u) != 0u;
            const float3 dir = dxrAirRayDir(
                guide, guided, dxrSampleOwenSobol2D(seed, frame * (rays / 2u) + (r >> 1u), ((r & 1u) != 0u) ? 47u : 42u));
            const float weight = rayShare / max(dxrAirCrowd(guide, dir), 1e-3f);
            bool hitBack;
            float least;
            float darkSteps;
            const float3 light = dxrAirLightAlongRay(
                pos, dir, seed, sampleIdx, sunDir, maxShadowDist, maxSteps, skyOpen, sClamp, ambientLuma,
                hitBack, least, darkSteps);
            float3 weightedLight = light * weight;
            const float wLuma = dot(weightedLight, lwAir);
            const float maxWeightedLuma = perRayLumaCap * rayShare;
            if (wLuma > maxWeightedLuma)
            {
                const float excess = wLuma - maxWeightedLuma;
                const float softLuma = maxWeightedLuma + (excess * maxWeightedLuma) / (excess + maxWeightedLuma);
                weightedLight *= (softLuma / wLuma);
            }
            dxrAirAdd(bounced, dir, weightedLight);
            missing += max(least - dot(light, lwAir), 0.0f) * weight;
            darkness += darkSteps * weight;
            backs += hitBack ? rayShare : 0.0f;
        }
        const uint rng = dxrSobolHash32(cell.x ^ (cell.y * 1973u) ^ (cell.z * 9277u) ^ (frame * 26699u));
        dxrAirAddLamps(pos, rng, lampsThrough, lampsAll);
        if (uDxrWaterParams.w > 0.5f)
        {
            dxrAirAddGlowStandIns(pos, dxrSampleOwenSobol2D(seed, frame, 45u), rng ^ 0x51A7u, sClamp, bounced);
        }
        if (hasSettledAir)
        {
            const float frameBouncedLuma = max(dot(float3(bounced[0].x, bounced[1].x, bounced[2].x), lwAir), 0.0f);
            const float maxFrameLuma = max(settledAirLuma * 3.2f + 0.14f, 0.30f);
            if (frameBouncedLuma > maxFrameLuma)
            {
                const float excessF = frameBouncedLuma - maxFrameLuma;
                const float softF = maxFrameLuma + (excessF * maxFrameLuma) / (excessF + maxFrameLuma);
                const float sF = softF / frameBouncedLuma;
                bounced[0] *= sF;
                bounced[1] *= sF;
                bounced[2] *= sF;
            }
        }
        // Where most rays meet backs the place is inside a solid thing, and nobody sees the light in there.
        newShare = saturate((0.9f - backs) * 2.5f);
    }

    const float keep = (farEnd > nearEnd) ? (1.0f - kAirNewShare) : 0.97f;
    const float add = kAirNewShare * newShare;
    float4 next[kAirPages];
    [unroll]
    for (uint c = 0u; c < 3u; ++c)
    {
        next[c] = known[c] * keep + bounced[c] * add;
        next[3u + c] = known[3u + c] * keep + lampsThrough[c] * add;
        next[6u + c] = known[6u + c] * keep + lampsAll[c] * add;
    }
    next[9] = known[9] * keep + float4(1.0f, missing, darkness, openSky) * add;
    [unroll]
    for (uint wp = 0u; wp < kAirPages; ++wp)
    {
        gridOut[uint3(cell.xy, cell.z + wp * kAirCells.z)] = all(isfinite(next[wp])) ? next[wp] : float4(0.0f, 0.0f, 0.0f, 0.0f);
    }
}
#endif
)";
    }
}

// The grid that was filled last, and the view it was filled in. Null until there is one.
extern ID3D12Resource* firedodoGetDxrAirLight(firedodo_dxr_air_light::View& outView) noexcept;
