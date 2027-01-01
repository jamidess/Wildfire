// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_weather_hlsl_shared_internal.h
 * @brief Single-source-of-truth HLSL builders shared across Prepass (cull_skin),
 *        Specialized Bindless Lit (lit_bindless), and Classic/Bindless Lit & Shadow (lit_classic)
 *        so terrain snow lift, crystalline snow sparkle, and Compute-Baked 3D Snow Blanket
 *        vertex evaluation remain bit-for-bit identical and cannot drift.
 */

#pragma once

#include <string>

namespace firedodo_d3d12_cutover
{
    // Shared terrain snow silhouette lift function (used by VSDepthVelocityBindlessMain,
    // VSLitMeshBindlessMain, VSLitMeshMain, and VSShadowBindlessMain).
    // Guarantees identical shoreFade (waterZ + 0.22..0.92m) and nearBlanketHandoff (21.0..28.2m)
    // across Z-Prepass, Forward Lit, and CSM Shadows so Early-Z DepthFunc=EQUAL never rejects terrain.
    inline std::string firedodoBuildWeatherTerrainSnowLiftHlsl(
        const char* funcName,
        const char* samplerBankExpr,
        bool wrapBindlessIfdef)
    {
        std::string s;
        s.reserve(2600u);
        s += "\n// Weather Phase 5 Stage 2C: Single-source 3D terrain snow silhouette lift (Prepass / Lit / Shadow).\n";
        s += "float ";
        s += funcName;
        s += "(float3 worldPosAbs)\n{\n";
        if (wrapBindlessIfdef)
        {
            s += "#ifdef FIREDODO_SM66_BINDLESS\n";
        }
        s += R"(    const uint p5Flags = uint(uWeatherFlowRainParams.w + 0.5f);
    if ((uPunctualAndWaveBCounts.w & 67108864u) == 0u ||
        (p5Flags & 16u) == 0u ||
        uWeatherSnowTrailParams.w <= 0.002f)
    {
        return 0.0f;
    }
    const float rawSnow = saturate(uWeatherSurfaceParams.y);
    if (rawSnow <= 0.05f)
    {
        return 0.0f;
    }
    const float waterZ = uLocalProbeCountAndParams.w;
    const float shoreFade = smoothstep(waterZ + 0.22f, waterZ + 0.92f, worldPosAbs.z);
    if (shoreFade <= 1e-3f)
    {
        return 0.0f;
    }
    const float2 centerXY = (uWeatherSnowTrailParams.z > 1e-6f)
        ? uWeatherSnowTrailParams.xy
        : uFrameCameraOriginAndTime.xy;
    const float distFade = 1.0f - smoothstep(55.0f, 95.0f, length(worldPosAbs.xy - centerXY));
    if (distFade <= 1e-3f)
    {
        return 0.0f;
    }
    const uint surfFlags = uint(uWeatherSurfaceParams.w + 0.5f);
    const float nearBlanketHandoff = ((surfFlags & 1u) != 0u && uWeatherShelterBounds.w > 1.0f)
        ? smoothstep(21.0f, 28.2f, length(worldPosAbs.xy - uFrameCameraOriginAndTime.xy))
        : 1.0f;
    if (nearBlanketHandoff <= 1e-3f)
    {
        return 0.0f;
    }
    float shelterVis = 1.0f;
    if ((surfFlags & 1u) != 0u && uWeatherShelterBounds.w > 1.0f && worldPosAbs.z < uWeatherShelterBounds.z)
    {
        const float2 sUv = float2(
            (worldPosAbs.x - uWeatherShelterBounds.x) * (1.0f / 64.0f) + 0.5f,
            0.5f - (worldPosAbs.y - uWeatherShelterBounds.y) * (1.0f / 64.0f));
        if (sUv.x > 0.01f && sUv.x < 0.99f && sUv.y > 0.01f && sUv.y < 0.99f)
        {
            Texture2D<float> shTex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8252u];
            SamplerState sClampVs = SamplerDescriptorHeap[)";
        s += samplerBankExpr;
        s += R"( + 8u];
            const float refD = clamp((uWeatherShelterBounds.z - (worldPosAbs.z + 0.35f)) * rcp(uWeatherShelterBounds.w), 0.0f, 0.9995f);
            const float roofD = shTex.SampleLevel(sClampVs, sUv, 0.0f);
            shelterVis = smoothstep(refD - 0.0025f, refD + 0.0010f, roofD);
        }
    }
    if (shelterVis <= 1e-3f)
    {
        return 0.0f;
    }
    const float driftWave =
        0.55f * sin(worldPosAbs.x * 0.27f + worldPosAbs.y * 0.19f) +
        0.45f * cos(worldPosAbs.x * 0.14f - worldPosAbs.y * 0.31f);
    float snowH = 0.74f + 0.26f * driftWave;
    if ((p5Flags & 1u) != 0u && uWeatherSnowTrailParams.z > 1e-6f && uWeatherFlowRainParams.z > 1e-3f)
    {
        const float2 tUv = (worldPosAbs.xy - uWeatherSnowTrailParams.xy) * uWeatherSnowTrailParams.z + 0.5f;
        if (tUv.x > 0.01f && tUv.x < 0.99f && tUv.y > 0.01f && tUv.y < 0.99f)
        {
            Texture2D<float4> trailTex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8199u];
            SamplerState sClampVs = SamplerDescriptorHeap[)";
        s += samplerBankExpr;
        s += R"( + 8u];
            const float4 raw = trailTex.SampleLevel(sClampVs, tUv, 0.0f);
            const float sigW = raw.r + raw.g;
            if (sigW > 1e-4f)
            {
                const float stampZ = (raw.b / sigW) + uWeatherFrontTiming.w;
                const float zMask = 1.0f - smoothstep(0.45f, 0.92f, abs(worldPosAbs.z - stampZ));
                const float w = zMask * saturate(uWeatherFlowRainParams.z);
                const float comp = saturate(raw.r) * w;
                const float rim = saturate(raw.g) * w;
                snowH = snowH * (1.0f - 0.96f * comp) + rim * 0.36f;
            }
        }
    }
    return clamp(uWeatherSnowTrailParams.w * 1.15f * smoothstep(0.04f, 0.42f, rawSnow) * shoreFade * distFade * nearBlanketHandoff * shelterVis * snowH, 0.0f, 0.28f);
)";
        if (wrapBindlessIfdef)
        {
            s += "#else\n    return 0.0f;\n#endif\n";
        }
        s += "}\n";
        return s;
    }

    // How the waves move the water, when it breaks and how the foam looks. The foam simulation, the water mesh and
    // the water pixels share this, so foam always sits where the surface that is drawn stands up.
    inline const char* firedodoGetWeatherOceanWhitecapSharedHlsl() noexcept
    {
        return R"(
// One point of the resting water and what the waves do to it. The waves of the three tiles are added up here,
// before anybody looks for crests that break.
struct FiredodoOceanPoint
{
    float3 move;    // xy = drawn together towards the crests, z = height (m)
    float2 slope;   // of the height
    float3 pull;    // how xy changes along x, along y and across
};

// 1 = flat water. At 0 the crest is pinched so hard that the surface stands up and falls over.
float firedodoOceanFold(float3 pull)
{
    return (1.0f + pull.x) * (1.0f + pull.y) - pull.z * pull.z;
}

// shape: x = significant wave height (m), y = trough scale, z = lean (m). Troughs become flatter than the crests
// are high, and the highest crests lean forward with the wind.
float3 firedodoOceanMove(float3 move, float3 shape, float2 windDir)
{
    const float s = move.z / (0.3f * max(shape.x, 0.02f));
    const float side = s * rsqrt(1.0f + s * s);
    const float z = move.z * (0.5f * (1.0f + shape.y) + 0.5f * (1.0f - shape.y) * side);
    const float tip = clamp(move.z / (0.6f * max(shape.x, 0.02f)), 0.0f, 1.4f);
    return float3(move.xy + windDir * (shape.z * tip * tip), z);
}

// Normal of the moved surface. Its z shrinks towards 0 where the crest stands up.
float3 firedodoOceanNormal(FiredodoOceanPoint p, float3 shape, float2 windDir)
{
    const float invH = 1.0f / max(shape.x, 0.02f);
    const float s = p.move.z * invH * (1.0f / 0.3f);
    const float invRoot = rsqrt(1.0f + s * s);
    const float side = s * invRoot;
    const float2 slope = p.slope * (0.5f * (1.0f + shape.y) + 0.5f * (1.0f - shape.y) * side * (1.0f + invRoot * invRoot));
    const float tip = p.move.z * invH * (1.0f / 0.6f);
    const float leanGrows = (tip > 0.0f && tip < 1.4f) ? (shape.z * 2.0f * tip * invH * (1.0f / 0.6f)) : 0.0f;
    const float2 lean = windDir * leanGrows;
    const float2 alongX = float2(1.0f + p.pull.x + lean.x * p.slope.x, p.pull.z + lean.y * p.slope.x);
    const float2 alongY = float2(p.pull.z + lean.x * p.slope.y, 1.0f + p.pull.y + lean.y * p.slope.y);
    return float3(
        alongX.y * slope.y - slope.x * alongY.y,
        slope.x * alongY.x - alongX.x * slope.y,
        alongX.x * alongY.y - alongX.y * alongY.x);
}

// Waves grow no higher than the water allows: 0 on dry land, 1 where it is more than 1.6 wave heights deep.
float firedodoOceanDepthFade(float depthM, float waveHeight)
{
    return saturate(0.62f * depthM / max(waveHeight, 0.20f));
}

// High waves break far out from the beach, low ones just at its edge. Returns the depth counted so that the surf
// always begins at 1.65: that is 1.5 wave heights.
float firedodoSurfDepth(float depthM, float waveHeight)
{
    return depthM * (1.65f / clamp(1.5f * waveHeight, 0.30f, 1.65f));
}

// How high the land is (m), far down where nobody knows. It lies in two maps around the camera (kSeaLandSpanM), a sharp
// one and one that reaches further than the waves. nearMap, farMap: xy = south west corner, z = 1 / width, 0 = none.
float firedodoOceanLand(Texture2DArray<float> land, SamplerState landSampler, float2 worldXY, float3 nearMap, float3 farMap)
{
    const float2 nearUv = (worldXY - nearMap.xy) * nearMap.z;
    const float2 farUv = (worldXY - farMap.xy) * farMap.z;
    const bool inNear = nearMap.z > 1e-6f && all(nearUv > 0.002f) && all(nearUv < 0.998f);
    const bool inFar = farMap.z > 1e-6f && all(farUv > 0.002f) && all(farUv < 0.998f);
    float height = -1.0e5f;
    if (inNear || inFar)
    {
        height = land.SampleLevel(landSampler, inNear ? float3(nearUv, 0.0f) : float3(farUv, 1.0f), 0.0f);
    }
    return height;
}

// How much a beach that is made of things rises to the east and to the north for each metre (CSSeaLand), 0 elsewhere
float2 firedodoOceanLandRises(Texture2DArray<float> land, SamplerState landSampler, float2 worldXY, float3 nearMap)
{
    uint wide, high, layers;
    land.GetDimensions(wide, high, layers);
    const float2 uv = (worldXY - nearMap.xy) * nearMap.z;
    if (layers < 4u || nearMap.z <= 1e-6f || any(uv <= 0.002f) || any(uv >= 0.998f))
    {
        return float2(0.0f, 0.0f);
    }
    return float2(land.SampleLevel(landSampler, float3(uv, 2.0f), 0.0f), land.SampleLevel(landSampler, float3(uv, 3.0f), 0.0f));
}

// Foam is kept as the share of the surface that it covers [0..1], x = fresh and y = old. What the maps or the graphics
// card average over a distance is then still the right amount.
// middle: where the near (xy) and the far map (zw) lie. crest: how much more than usual the surface is pinched, in
// standard deviations. Beyond the maps the foam lies where the crests are pinched the most, as much of it as the maps
// would have. Where a pixel is too long to tell one crest from the next, it is spread out evenly.
// place: the same point counted along with the floating foam. It stays the same over a region border, where rest jumps.
float2 firedodoOceanFoamAt(Texture2DArray<float4> maps, SamplerState mapSampler, float2 rest, float2 restDx, float2 restDy,
                           float4 middle, float share, float crest, float2 place)
{
    const float2 nearAt = rest - middle.xy;
    const float2 farAt = rest - middle.zw;
    const float nearWeight = 1.0f - smoothstep(62.0f, 78.0f, max(abs(nearAt.x), abs(nearAt.y)));
    const float farWeight = 1.0f - smoothstep(260.0f, 315.0f, max(abs(farAt.x), abs(farAt.y)));
    float2 foam = float2(0.0f, 0.0f);
    if (farWeight < 1.0f && share > 1e-5f)
    {
        const float pixel = sqrt(max(dot(restDx, restDx), dot(restDy, restDy)));
        // Some waves are higher than others, so the crests that break change from one tile of waves to the next. The
        // pattern starts over every 4000 m, as place does.
        const float2 turn = place * (6.2831853f / 4000.0f);
        const float group = 0.35f * sin(turn.x * 8.0f + turn.y * 3.0f) * sin(turn.y * 10.0f - turn.x * 4.0f);
        const float above = crest + group - (1.85f * sqrt(-log(share)) - 2.57f);
        const float even = share * max(0.93f + 1.12f * crest, 0.0f);
        const float amount = lerp(even, saturate(0.5f * above), 0.65f * (1.0f - smoothstep(1.2f, 4.5f, pixel)));
        foam = float2(amount * smoothstep(0.3f, 1.6f, above), amount);
    }
    if (farWeight > 0.0f && nearWeight < 1.0f)
    {
        const float inv = 1.0f / 640.0f;
        foam = lerp(foam, maps.SampleGrad(mapSampler, float3(farAt * inv + 0.5f, 1.0f), restDx * inv, restDy * inv).rg, farWeight);
    }
    if (nearWeight > 0.0f)
    {
        const float inv = 1.0f / 160.0f;
        foam = lerp(foam, maps.SampleGrad(mapSampler, float3(nearAt * inv + 0.5f, 0.0f), restDx * inv, restDy * inv).rg, nearWeight);
    }
    return foam;
}

// How the fine layer of the foam pattern lies: 2 m wide and turned, so that it never repeats together with the coarse one
static const float2x2 kOceanFoamTurn = float2x2(0.40f, -0.30f, 0.30f, 0.40f);

// Turns the share into a pattern that covers just as much. foamPattern: weather_water_foam.png, to which the numbers are
// fitted. place: the same point counted along with the floating foam. footprint: what one pixel averages over (m).
// Returns x = how much is covered here, y = how fresh it is.
float2 firedodoOceanFoamCover(float2 foam, Texture2D<float4> foamPattern, SamplerState patternSampler, float2 place,
                              float2 placeDx, float2 placeDy, float footprint)
{
    const float4 coarse = foamPattern.SampleGrad(patternSampler, place * 0.16f, placeDx * 0.16f, placeDy * 0.16f);
    const float4 fine = foamPattern.SampleGrad(patternSampler, mul(kOceanFoamTurn, place) + float2(0.37f, 0.61f), mul(kOceanFoamTurn, placeDx), mul(kOceanFoamTurn, placeDy));
    const float share = saturate(max(foam.x, foam.y));
    const float fresh = saturate(foam.x / max(share, 1e-3f));
    const float lost = saturate((log2(max(footprint, 1e-4f)) + 6.0f) * (1.0f / 7.0f));
    const float solid = coarse.r * 0.55f + fine.r * 0.45f;
    const float lace = max(coarse.g * 0.90f, fine.g * 0.80f) * 0.75f + coarse.b * 0.25f;
    const float middle = lerp(0.433f, 0.548f, fresh);
    const float detail = middle + (lerp(lace, solid, fresh) - middle + 0.094f * lost * (1.0f - fresh)) / (1.0f - 0.7f * lost);
    const float limit = lerp(0.83f - 0.80f * share, 0.88f - 0.65f * share - 0.20f * pow(share, 16.0f), fresh)
                      - 0.16f * fresh * (1.0f - fresh) * (1.0f - 2.0f * share) + 0.05f * exp2(-40.0f * share);
    const float edge = 0.11f + 0.33f * lost;
    const float drawn = smoothstep(limit - edge, limit + edge, detail) * saturate(share * 50.0f);
    return float2(lerp(drawn, share, lost * sqrt(lost)), fresh);
}

// In a hard wind a part of the old foam does not lie where it was made: it has gathered in long thin streaks along the
// wind.
static const float kOceanFoamInStreaks = 0.35f;

// How much of the water the streaks hide here [0..1]. Their pattern is channel a of weather_water_foam.png: a streak runs
// where it is more than 1 - sqrt(share). axisAndShift: uWaterStreakAxisAndShift, share: foam in the streaks.
float firedodoOceanStreaks(Texture2D<float4> foamPattern, SamplerState patternSampler, float2 rest, float2 restDx,
                           float2 restDy, float4 axisAndShift, float share)
{
    const float2x2 turn = float2x2(axisAndShift.yx * float2(1.0f / 3.0f, -1.0f / 3.0f), axisAndShift.xy);
    const float2 at = mul(turn, rest) - axisAndShift.zw;
    const float2 dx = mul(turn, restDx);
    const float2 dy = mul(turn, restDy);
    // Lumps and bubbles, drawn out along the wind, fray the edges and leave holes. The place starts over after one
    // pattern, so theirs has to be repeated a whole number of times in it.
    const float2 lumps = foamPattern.SampleGrad(patternSampler, at * 11.0f, dx * 11.0f, dy * 11.0f).rg;
    const float2 bubbles = foamPattern.SampleGrad(patternSampler, at * 41.0f + 0.37f, dx * 41.0f, dy * 41.0f).rg;
    const float bend = ((lumps.r - 0.55f) * 0.55f + (bubbles.r - 0.55f) * 0.22f) / 40.0f;
    const float pattern = foamPattern.SampleGrad(patternSampler, at + float2(0.0f, bend), dx, dy).a;
    const float limit = 1.0f - sqrt(saturate(share * 2.1f));
    const float drawn = smoothstep(limit - 0.08f, limit + 0.08f, pattern) *
        saturate(0.26f + 0.5f * (lumps.g + bubbles.g)) * saturate(share * 400.0f);
    // Where a pixel is wider than the streaks there is only more and less of them to see.
    const float across = 40.0f * sqrt(dx.y * dx.y + dy.y * dy.y);
    return lerp(drawn, 3.0f * share * pattern, smoothstep(0.08f, 0.40f, across));
}
)";
    }

    // The light that the waves throw on the bottom of the sea, for the bottom itself when the eye is under water and
    // for the bottom that is seen through the water from above.
    inline const char* firedodoGetWaterCausticsHlsl() noexcept
    {
        return R"(
float2 firedodoCausticsHash2(float2 p)
{
    const float3 p3 = frac(float3(p.xyx) * float3(0.1031f, 0.1030f, 0.0973f));
    const float d = dot(p3, p3.yzx + 33.33f);
    return frac((p3.xx + p3.yz) * (p3.zy + d));
}

// How near this is to the border between two cells [0..1]. The middles of the cells move and the borders are bent.
float firedodoCausticsBorder(float2 at, float t)
{
    const float2 p = at + 0.20f * sin(at.yx * float2(2.3f, 2.1f) + t * float2(0.9f, -0.8f) + float2(0.0f, 0.6f))
                        + 0.09f * sin(at.yx * float2(5.1f, 4.7f) + t * float2(-1.3f, 1.1f) + float2(1.7f, 0.0f));
    const float2 cell = floor(p);
    const float2 f = p - cell;
    float nearest = 8.0f;
    float second = 8.0f;
    [unroll]
    for (int y = -1; y <= 1; ++y)
    {
        [unroll]
        for (int x = -1; x <= 1; ++x)
        {
            const float2 g = float2(float(x), float(y));
            const float2 r = g + 0.5f + 0.42f * sin(t + 6.2831853f * firedodoCausticsHash2(cell + g)) - f;
            const float dSq = dot(r, r);
            second = min(second, max(nearest, dSq));
            nearest = min(nearest, dSq);
        }
    }
    return saturate(1.0f - (sqrt(second) - sqrt(nearest)));
}

// The light at a place as it is with the waves compared with the light without them: 1 on the average, more in the
// lines and less between them. meshM: how wide the meshes are, sharp: 2 = soft lines, 5 = thin and bright ones.
// Two nets move through each other, and only where both have a line does the light gather.
float firedodoCausticsNet(float2 at, float meshM, float t, float sharp)
{
    const float2 p = at / meshM;
    const float slower = t * sqrt(0.42f / meshM);
    const float both = min(firedodoCausticsBorder(p, slower),
                           firedodoCausticsBorder(float2(0.8f * p.x + 0.6f * p.y, 0.8f * p.y - 0.6f * p.x) + float2(7.3f, 3.1f),
                                                  2.0f - 0.83f * slower));
    return pow(both, sharp) * (1.03f + 0.506f * sharp + 0.0724f * sharp * sharp);
}

// What the waves add to the light on the bottom and take from it, as a share of the light that is there [-0.9..].
// waterZ: the water at rest. The net must not follow the surface up and down, or it seems to lie on the waves.
float3 firedodoEvalWaterCausticsLinear(float3 worldPos, float waterZ, bool isCameraUnderwater, float sunShadowVis)
{
    if ((uPunctualAndWaveBCounts.w & 32768u) == 0u)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float intensity = clamp(uWaterCausticsAndShadowDetailParams.x, 0.0f, 2.5f);
    const float sunSeen = saturate(sunShadowVis) * uWeatherDaylightShares.y; // clouds may hide it
    const float waterDepth = waterZ - worldPos.z;
    if (intensity <= 1e-4f || sunSeen <= 1e-4f || waterDepth <= 0.005f || (!isCameraUnderwater && waterDepth >= 7.0f))
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float rawSunLenSq = dot(uSunDirAndIntensity.xyz, uSunDirAndIntensity.xyz);
    const float3 sunDir = (rawSunLenSq > 1e-6f)
        ? (uSunDirAndIntensity.xyz * rsqrt(rawSunLenSq))
        : float3(0.0f, 0.0f, 1.0f);
    // R78 (A9): Gate caustics cleanly by true sun elevation and live EEP sunlight so night and
    // shadowed seabeds under docks/bridges do not glow with artificial caustics.
    const float sunElev = smoothstep(0.02f, 0.35f, sunDir.z);
    const float3 sunTint = clamp(uEepRawSunlightAndDensityMult.xyz, float3(0.0f, 0.0f, 0.0f), float3(2.0f, 2.0f, 2.0f));
    if (sunElev <= 1e-4f || max(sunTint.r, max(sunTint.g, sunTint.b)) <= 1e-4f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    // Where the light that falls on this place came through the surface. Red bends a little less than blue.
    const float3 incRay = normalize(float3(-sunDir.x, -sunDir.y, -max(abs(sunDir.z), 0.22f)));
    const float3 refrRay = refract(incRay, float3(0.0f, 0.0f, 1.0f), 0.7501875f);
    const float2 surfXY = worldPos.xy - refrRay.xy * (waterDepth / max(-refrRay.z, 0.25f));
    const float2 apart = refrRay.xy * (0.014f * min(waterDepth, 6.0f));
    const float t = uCameraOriginAndTime.w;

    // The deeper the bottom, the longer the waves that gather their light there: 0.2 m wide meshes at a depth of
    // 0.25 m, 0.4 m at 1 m, 0.8 m at 4 m. A net keeps its size and one gives way to the next, because a net that
    // was stretched with the depth would slide over the bottom.
    const float size = clamp(1.0f + 0.5f * log2(max(waterDepth, 0.05f)), 0.0f, 2.4f);
    const float whole = floor(size);
    const float next = smoothstep(0.3f, 0.7f, size - whole);
    const float sharp = lerp(4.5f, 2.2f, smoothstep(1.0f, 6.0f, waterDepth));
    float2 net = float2(0.0f, 0.0f);
    [branch]
    if (next < 1.0f)
    {
        const float meshM = 0.21f * exp2(whole);
        net += (1.0f - next) * float2(firedodoCausticsNet(surfXY + apart, meshM, t, sharp),
                                      firedodoCausticsNet(surfXY - apart, meshM, t, sharp));
    }
    [branch]
    if (next > 0.0f)
    {
        const float meshM = 0.42f * exp2(whole);
        net += next * float2(firedodoCausticsNet(surfXY + apart, meshM, t, sharp),
                             firedodoCausticsNet(surfXY - apart, meshM, t, sharp));
    }

    // Only the light of the sun is gathered, and deep down the water has scattered some of it.
    const float3 fromSun = sunTint / (sunTint + 0.35f) * (sunSeen * sunElev);
    const float left = smoothstep(0.02f, 0.45f, waterDepth) * exp(-0.10f * min(waterDepth, 18.0f)) *
        (isCameraUnderwater ? 1.0f : smoothstep(7.0f, 5.2f, waterDepth));
    // Up to about 1 the slider moves light from between the lines to them. After that there is hardly any left to move,
    // and only the lines get brighter.
    const float strength = min(0.95f * intensity, 0.65f + 0.28f * intensity);
    const float3 moved = float3(net.x, 0.5f * (net.x + net.y), net.y) - 1.0f;
    return (max(moved, 0.0f) * strength + min(moved, 0.0f) * min(strength, 0.9f)) * fromSun * left;
}
)";
    }

    // Where the foam lies along everything that the water meets. The depth of the picture without the water shows it.
    inline const char* firedodoGetWaterEdgeHlsl() noexcept
    {
        return R"(
// Whatever stands in the water, a beach, a wall, a post, a boat or somebody who wades, hides the water behind it from
// the camera. What lies below the surface hides nothing of it, so nothing is found over a sunken rock or a fish.

// How far in front of a place on the water the picture shows something: 0 = there, 1 = at the camera, less than 0 =
// further away. clip: x, y and w of the place in the picture, terms: depth = x + y / w. Between the pixels the depth
// of a slope is exact, so that the edge of a beach does not fall into stripes, but an outline stays an outline.
float firedodoHidesWater(Texture2D<float> before, SamplerState clampLinear, float2 size, float3 clip, float2 terms)
{
    const float2 at = (float2(clip.x, -clip.y) * (0.5f / clip.z) + 0.5f) * size - 0.5f;
    const float2 part = frac(at);
    const float4 four = before.GatherRed(clampLinear, (floor(at) + 1.0f) / size) - terms.x; // w and z lie above x and y
    const float2 across = lerp(four.wx, four.zy, part.x);
    float depth = lerp(across.x, across.y, part.y);
    const float2 most = max(abs(four.xy), abs(four.zw));
    const float2 least = min(abs(four.xy), abs(four.zw));
    if (min(least.x, least.y) < 0.95f * max(most.x, most.y))
    {
        const float2 side = part.x > 0.5f ? four.zy : four.wx;
        depth = part.y > 0.5f ? side.y : side.x;
    }
    return 1.0f - terms.y / (clip.z * (abs(depth) > 1e-9f ? depth : 1e-9f));
}

// Where one look around just meets a post and the next place's does not, the foam changes at once: its patches would have
// the straight edges of the post. So the looks go a little askew, and differently from place to place [-0.5..0.5].
// place: on the water (m), footprint: how far a pixel reaches there (m). Far away it would only flicker.
float2 firedodoEdgeAskew(float2 place, float footprint)
{
    return (float2(firedodoWeatherNoise2D(place * 12.0f), firedodoWeatherNoise2D(place * 12.0f + 37.3f)) - 0.5f)
         * saturate(2.0f - 35.0f * footprint);
}

static const float3 kFiredodoNoBank = float3(0.0f, 0.0f, 1.0e5f);

// How much of the water around a place is taken up by what stands in it: 0 = open water, 0.5 = right at a long wall or
// at the edge of a beach, more in a corner. before: the depth of the picture without the water, size: its pixels,
// water: the place, counted from the camera, reach: how far around it (m), askew: firedodoEdgeAskew.
// bank: a beach that this depth lacks, because one sees through its texture further out. xy = how much it rises to the
// east and to the north for each metre, z = how far under the water it lies at the place (m), kFiredodoNoBank = none.
// uUnjitteredViewProj is what the picture was drawn with, so it has the shift of the antialiasing, whatever its name
// says: without that the edge of a flat beach would jump to and fro.
float firedodoWaterTakenUp(Texture2D<float> before, SamplerState clampLinear, float2 size, float3 water, float reach, float2 askew, float3 bank)
{
    if (water.z > -0.05f)
    {
        return 0.0f; // the eye is no higher than the water
    }
    const float3 ahead = uUnjitteredViewProj[3].xyz;
    const float a = dot(uUnjitteredViewProj[2].xyz, ahead) / max(dot(ahead, ahead), 1e-12f);
    const float2 terms = float2(a, uUnjitteredViewProj[2].w - a * uUnjitteredViewProj[3].w);
    const float3 toEast = float3(uUnjitteredViewProj[0].x, uUnjitteredViewProj[1].x, ahead.x); // a metre along the water in the picture
    const float3 toNorth = float3(uUnjitteredViewProj[0].y, uUnjitteredViewProj[1].y, ahead.y);
    const float3 upwards = float3(uUnjitteredViewProj[0].z, uUnjitteredViewProj[1].z, ahead.z);
    const float3 place = mul(uUnjitteredViewProj, float4(water, 1.0f)).xyw;
    const float grain = 0.002f + 0.0001f * length(water);
    const float within = 0.25f + 0.15f * reach; // half of the looks stay so near that they find a post
    float2 way = float2(1.0f, 0.0f);
    float taken = 0.0f;
    float asked = 0.0f;
    [loop]
    for (uint i = 0u; i < 16u; ++i)
    {
        const float share = (float(i & 7u) + 0.5f) * 0.125f;
        const float far = i < 8u ? within * share : lerp(within, reach, share);
        const float bent = min(far, 0.35f);
        const float2 aside = way * (far + 0.4f * askew.x * bent) + float2(-way.y, way.x) * (0.5f * askew.y * bent);
        way = float2(way.x * -0.7373688f - way.y * 0.6754903f, way.x * 0.6754903f + way.y * -0.7373688f); // the golden angle on
        const float3 clip = place + toEast * aside.x + toNorth * aside.y;
        if (clip.z < 0.05f || max(abs(clip.x), abs(clip.y)) >= clip.z)
        {
            continue; // not in the picture
        }
        asked += 1.0f - 0.85f * far / reach;
        const float nearer = firedodoHidesWater(before, clampLinear, size, clip, terms);
        const float high = -nearer * water.z; // what the picture shows is this far above the water
        const float bankHigh = dot(bank.xy, aside) - bank.z;
        if (bankHigh > max(high, grain))
        {
            taken += saturate((bankHigh - grain) * 100.0f) * saturate(1.0f - 0.85f * length(aside) / reach);
        }
        else if (high > grain)
        {
            const float2 back = -nearer * (water.xy + aside); // from the place that is looked at to what is seen there
            const float away01 = length(aside + back) / reach;
            // It counts little by little, so that the foam does not end in steps.
            float stands = saturate(max((high - grain) * 100.0f, length(back) * 16.0f)) * saturate(1.0f - 0.85f * away01) * step(away01, 1.0f);
            if (high > 0.6f)
            {
                // A wall, or something that is only above the water? Then its foot is not where it should be.
                const float2 foot = aside + back;
                const float3 footClip = place + toEast * foot.x + toNorth * foot.y + upwards * 0.04f;
                const float beside = footClip.z > 0.05f ? firedodoHidesWater(before, clampLinear, size, footClip, terms) : 1.0f;
                stands *= abs(beside) * length(water + float3(foot, 0.04f)) < 0.25f ? 1.0f : 0.0f;
            }
            taken += stands;
        }
    }
    return taken / max(asked, 1e-3f);
}

// Which share of the water is white there: x = fresh, y = all of it. taken: firedodoWaterTakenUp, wash: how far in the
// water has run right now [0..1], strength: how much of it the user wants [0..1.5]
float2 firedodoEdgeFoam(float taken, float wash, float strength)
{
    const float near01 = saturate(1.5f * taken / (taken + 0.25f)); // a thin post takes up little, and has its foam too
    const float fresh = strength * 0.85f * smoothstep(0.80f - 0.45f * wash, 1.0f, near01);
    const float left = strength * 0.50f * smoothstep(0.0f, 0.6f, near01); // what the last waves have left
    return saturate(float2(fresh, max(fresh, left)));
}
)";
    }

    // Shared pinpoint diamond snow crystal sparkle (used by lit_bindless and lit_classic).
    inline const char* firedodoGetWeatherSnowSparkleHlsl() noexcept
    {
        return R"(
// Sub-centimeter circular diamond micro-crystal sparkle (~1.6mm pinpoint, view-dependent, zero 5cm square tiles!)
float firedodoWeatherSnowSparkle(float2 sampleXY, float3 N, float3 V, float camDist, float comp, float rim, float slushMix)
{
    const float distFade = 1.0f - smoothstep(1.2f, 11.0f, camDist);
    if (distFade <= 1e-3f)
    {
        return 0.0f;
    }
    const float2 p = sampleXY * 118.0f;
    const float2 cell = floor(p);
    const float2 f = frac(p);
    const float h0 = firedodoWeatherHash21(cell + float2(13.7f, 41.3f));
    const float h1 = firedodoWeatherHash21(cell + float2(71.9f, 19.1f));
    const float h2 = firedodoWeatherHash21(cell + float2(37.3f, 89.7f));
    const float2 center = float2(0.24f + 0.52f * h0, 0.24f + 0.52f * h1);
    const float dotMask = smoothstep(0.19f, 0.03f, length(f - center)) * step(0.56f - rim * 0.12f, h2);
    if (dotMask <= 1e-3f)
    {
        return 0.0f;
    }
    const float3 microN = normalize(N + float3((h0 - 0.5f) * 1.25f, (h1 - 0.5f) * 1.25f, 0.22f));
    const float3 L = (dot(uPbrSelectedWorldLightAndLightnormY.xyz, uPbrSelectedWorldLightAndLightnormY.xyz) > 1e-6f)
        ? normalize(uPbrSelectedWorldLightAndLightnormY.xyz)
        : normalize(float3(0.4f, 0.5f, 0.75f));
    const float3 H = normalize(V + L);
    const float specSun = pow(saturate(dot(microN, H)), 44.0f);
    const float specSky = pow(saturate(dot(microN, normalize(V + float3(0.0f, 0.0f, 1.0f)))), 36.0f) * 0.45f;
    return dotMask * max(specSun, specSky) * distFade * (1.0f - comp * 0.65f) * (1.0f - slushMix * 0.80f);
}
)";
    }

    // The light under the clouds of the personal weather (firedodo_weather_daylight.h), for everything that is lit
    // outdoors: meshes, avatars far away, foam and the sky itself. uWeatherDaylight.w is 0 in every other weather.
    inline const char* firedodoGetWeatherDaylightSharedHlsl() noexcept
    {
        return R"(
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
)";
    }

    // Shared Weather Phase 6 Thermal Surface FX (Window Frost, Frozen Puddles / Black Ice, and Outdoor Hoarfrost)
    // shared identically by lit_bindless.cpp and lit_classic.cpp so opaque & AlphaMask/AlphaBlend match 1:1.
    inline const char* firedodoGetWeatherThermalSurfaceSharedHlsl() noexcept
    {
        return R"(
void firedodoWeatherApplyWindowFrost(
    float3 worldPos,
    float3 geomN,
    float3 viewDir,
    float camDist,
    float frostAmt,
    bool useLinearAlbedo,
    inout float3 ioAlbedo,
    inout float ioRoughness,
    inout float3 ioN,
    inout float ioAlpha)
{
    if (frostAmt <= 0.01f || camDist > 65.0f)
    {
        return;
    }
    const float distFade = 1.0f - smoothstep(38.0f, 65.0f, camDist);
    const float effAmt = saturate(frostAmt) * distFade;
    if (effAmt <= 0.01f)
    {
        return;
    }
    // Wall-orientation invariant 2D glass plane coordinates (no stretching on X or Y walls)
    const float2 hN = geomN.xy;
    const float hLen = length(hN);
    const float2 glassTan = (hLen > 1e-3f) ? float2(-hN.y / hLen, hN.x / hLen) : float2(1.0f, 0.0f);
    const float2 gXY = float2(dot(worldPos.xy, glassTan), worldPos.z);

    // Dendritic domain-warped ice fern crystals
    const float nCoarse = firedodoWeatherNoise2D(gXY * 2.4f + float2(3.1f, -5.7f));
    const float nMed = firedodoWeatherNoise2D(gXY * 9.5f + float2(nCoarse * 1.45f, -nCoarse * 1.15f));
    const float nFine = firedodoWeatherNoise2D(gXY * 34.0f + float2(-nMed * 2.10f, nMed * 1.85f));
    const float cField = nCoarse * 0.48f + nMed * 0.34f + nFine * 0.18f;
    const float frostMask = smoothstep(0.68f - effAmt * 0.44f, 0.90f - effAmt * 0.22f, cField) * effAmt;
    if (frostMask <= 0.008f)
    {
        return;
    }
    const float fEps = 0.012f;
    const float nFx = firedodoWeatherNoise2D((gXY + float2(fEps, 0.0f)) * 28.0f + float2(-nMed * 1.8f, nMed * 1.6f));
    const float nFy = firedodoWeatherNoise2D((gXY + float2(0.0f, fEps)) * 28.0f + float2(-nMed * 1.8f, nMed * 1.6f));
    const float2 bevelG = float2(nFx - nFine, nFy - nFine) * (0.28f * frostMask);
    const float3 t3 = float3(glassTan.x, glassTan.y, 0.0f);
    ioN = normalize(ioN + t3 * bevelG.x + float3(0.0f, 0.0f, bevelG.y));
    const float3 frostCol = useLinearAlbedo ? float3(0.84f, 0.91f, 0.98f) : float3(0.92f, 0.96f, 0.99f);
    const float sparkle = firedodoWeatherSnowSparkle(gXY * 0.85f, ioN, viewDir, camDist, 0.0f, 0.35f, 0.0f);
    ioAlbedo = lerp(ioAlbedo, frostCol + float3(0.55f, 0.68f, 0.85f) * (sparkle * (useLinearAlbedo ? 0.85f : 0.45f)), frostMask * 0.78f);
    ioRoughness = lerp(ioRoughness, lerp(0.32f, 0.52f, nFine), frostMask * 0.88f);
    ioAlpha = saturate(max(ioAlpha, lerp(ioAlpha, 0.68f, frostMask * 0.72f)));
}

void firedodoWeatherApplyFrozenPuddle(
    float3 worldPos,
    float puddleMask,
    float iceFreeze,
    bool useLinearAlbedo,
    inout float3 ioAlbedo,
    inout float ioRoughness,
    inout float3 ioN)
{
    if (puddleMask <= 0.01f || iceFreeze <= 0.02f)
    {
        return;
    }
    const float fz = saturate(iceFreeze);
    const float iceRim = smoothstep(0.02f, 0.32f, puddleMask) * (1.0f - smoothstep(0.45f, 0.88f, puddleMask)) * fz;
    const float nC = firedodoWeatherNoise2D(worldPos.xy * 4.8f + float2(1.7f, -2.3f));
    const float crackLine = (1.0f - smoothstep(0.0f, 0.032f, abs(nC - 0.5f))) * puddleMask * fz;
    const float bubbles = smoothstep(0.76f, 0.92f, firedodoWeatherNoise2D(worldPos.xy * 26.0f + float2(-6.1f, 3.9f))) * puddleMask * fz;
    const float3 iceCol = useLinearAlbedo ? float3(0.56f, 0.68f, 0.80f) : float3(0.76f, 0.84f, 0.91f);
    const float iceTintW = saturate(iceRim * 0.62f + crackLine * 0.55f + bubbles * 0.30f + puddleMask * fz * 0.14f);
    ioAlbedo = lerp(ioAlbedo, iceCol, iceTintW);
    ioRoughness = lerp(ioRoughness, lerp(0.065f, 0.24f, saturate(iceRim * 0.85f + crackLine * 0.65f + bubbles * 0.35f)), puddleMask * fz);
    const float nCx = firedodoWeatherNoise2D((worldPos.xy + float2(0.018f, 0.0f)) * 4.8f + float2(1.7f, -2.3f));
    const float nCy = firedodoWeatherNoise2D((worldPos.xy + float2(0.0f, 0.018f)) * 4.8f + float2(1.7f, -2.3f));
    const float2 crackSlope = float2(nCx - nC, nCy - nC) * ((0.18f + 0.65f * crackLine) * puddleMask * fz);
    ioN = normalize(ioN + float3(crackSlope.x, crackSlope.y, 0.0f));
}

void firedodoWeatherApplyHoarfrost(
    float3 worldPos,
    float3 viewDir,
    float camDist,
    float rawFrost,
    float rawSnow,
    bool useLinearAlbedo,
    inout float3 ioAlbedo,
    inout float ioRoughness,
    inout float3 ioN)
{
    const float frostAmt = saturate(rawFrost) * (1.0f - saturate(rawSnow * 1.45f));
    const float aboveWater = smoothstep(-0.02f, 0.28f, worldPos.z - uLocalProbeCountAndParams.w);
    if (frostAmt * aboveWater <= 0.01f)
    {
        return;
    }
    const float fN0 = firedodoWeatherNoise2D(worldPos.xy * 0.55f + float2(4.1f, -3.3f));
    const float fN1 = firedodoWeatherNoise2D(worldPos.xy * 2.80f + float2(worldPos.z * 1.70f, -worldPos.z * 1.30f));
    const float upFrost = smoothstep(-0.18f, 0.65f, ioN.z) * 0.78f + 0.22f;
    const float fField = fN0 * 0.60f + fN1 * 0.40f + upFrost * 0.28f;
    const float fMask = smoothstep(0.46f - frostAmt * 0.34f, 0.84f - frostAmt * 0.16f, fField) * frostAmt * aboveWater;
    const float edgeCatch = pow(1.0f - saturate(dot(ioN, viewDir)), 2.2f) * 0.26f;
    const float effFrost = saturate(fMask * 0.62f + fMask * edgeCatch);
    if (effFrost <= 0.004f)
    {
        return;
    }
    const float3 frostCol = useLinearAlbedo ? float3(0.80f, 0.86f, 0.93f) : float3(0.90f, 0.93f, 0.97f);
    const float sparkle = firedodoWeatherSnowSparkle(
        worldPos.xy * 1.35f + float2(worldPos.z * 0.70f, -worldPos.z * 0.40f),
        ioN, viewDir, camDist, 0.0f, 0.35f, 0.0f);
    ioAlbedo = lerp(ioAlbedo, frostCol + float3(0.55f, 0.66f, 0.80f) * (sparkle * (useLinearAlbedo ? 0.90f : 0.45f)), effFrost);
    ioRoughness = lerp(ioRoughness, 0.38f, effFrost * 0.55f);
}
)";
    }

    // Shared Compute-Baked 2-Ring 3D Draped Snow Blanket vertex evaluation (reads SRV slot 8200u).
    // Used identically by BOTH VSSnowBlanketPrepassBindlessMain and VSSnowBlanketLitBindlessMain:
    // - Eliminates ~580M per-frame shelter loads (baked once per frame by CSWeatherSnowBlanketBake).
    // - Performs fast homogeneous clip-space frustum culling per quad before normal assembly.
    // - Guarantees bit-for-bit identical Prepass / Lit depth (zero DepthFunc=EQUAL cracks).
    inline const char* firedodoGetWeatherSnowBlanketSharedVsEvalHlsl() noexcept
    {
        return R"(
static const uint  kSbBakeR0Cells = 240u;
static const uint  kSbBakeR1Cells = 256u;
static const uint  kSbBakeR0Count = 57600u; // 240 * 240
static const uint  kSbBakeR1OffX  = 255u;   // Ring 0: [0..240], Ring 1: [255..511] in 512x264 RGBA32F
static const float kSbBakeStep0M  = 0.075f;
static const float kSbBakeStep1M  = 0.225f;
static const float kSbBakeSnapM   = 1.125f; // exact LCM(0.075, 0.225, 0.125)

bool firedodoEvalBakedSnowBlanketVertex(
    uint vertexId,
    uint instanceId,
    out float3 outWorldCamRel,
    out float4 outPosCS,
    out float3 outNormalWS,
    out float2 outMyXY)
{
    outWorldCamRel = float3(0.0f, 0.0f, 0.0f);
    outPosCS = float4(2.0f, 2.0f, 2.0f, 1.0f);
    outNormalWS = float3(0.0f, 0.0f, 1.0f);
    outMyXY = float2(0.0f, 0.0f);

    const uint p5Flags = uint(uWeatherFlowRainParams.w + 0.5f);
    const uint surfFlags = uint(uWeatherSurfaceParams.w + 0.5f);
    if ((uPassModeAndFlags & 262144u) != 0u ||
        (uPunctualAndWaveBCounts.w & 67108864u) == 0u ||
        (p5Flags & 16u) == 0u ||
        (surfFlags & 1u) == 0u ||
        uWeatherSnowTrailParams.w <= 0.002f ||
        uWeatherSurfaceParams.y <= 0.04f)
    {
        return false;
    }

    bool isRing1 = (instanceId >= kSbBakeR0Count);
    const float2 snapCenter = floor(uFrameCameraOriginAndTime.xy / kSbBakeSnapM) * kSbBakeSnapM;
    uint qx = 0u;
    uint qy = 0u;
    uint ringOffX = 0u;
    uint maxGrid = kSbBakeR0Cells;
    float stepM = kSbBakeStep0M;
    float2 gridOrig = snapCenter - float2(9.0f, 9.0f);
    if ((uDrawPacketIndex & 0x80000000u) != 0u)
    {
        // CPU frustum-culled tiled submission: bit31=tiled, bit30=ring1, bits0..7=startX, 8..15=startY, 16..23=tileW.
        isRing1 = ((uDrawPacketIndex & 0x40000000u) != 0u);
        const uint tileStartX = (uDrawPacketIndex & 255u);
        const uint tileStartY = ((uDrawPacketIndex >> 8u) & 255u);
        const uint tileW = max((uDrawPacketIndex >> 16u) & 255u, 1u);
        qx = tileStartX + (instanceId % tileW);
        qy = tileStartY + (instanceId / tileW);
        if (isRing1)
        {
            if (qx >= kSbBakeR1Cells || qy >= kSbBakeR1Cells)
            {
                return false;
            }
            if (qx >= 88u && qx < 168u && qy >= 88u && qy < 168u)
            {
                return false;
            }
            ringOffX = kSbBakeR1OffX;
            maxGrid = kSbBakeR1Cells;
            stepM = kSbBakeStep1M;
            gridOrig = snapCenter - float2(28.8f, 28.8f);
        }
        else if (qx >= kSbBakeR0Cells || qy >= kSbBakeR0Cells)
        {
            return false;
        }
    }
    else if (!isRing1)
    {
        qx = instanceId % kSbBakeR0Cells;
        qy = instanceId / kSbBakeR0Cells;
    }
    else
    {
        const uint r1Id = instanceId - kSbBakeR0Count;
        qx = r1Id % kSbBakeR1Cells;
        qy = r1Id / kSbBakeR1Cells;
        if (qy >= kSbBakeR1Cells)
        {
            return false;
        }
        // Skip inner [-9m..+9m] square covered at 3x resolution by Ring 0
        if (qx >= 88u && qx < 168u && qy >= 88u && qy < 168u)
        {
            return false;
        }
        ringOffX = kSbBakeR1OffX;
        maxGrid = kSbBakeR1Cells;
        stepM = kSbBakeStep1M;
        gridOrig = snapCenter - float2(28.8f, 28.8f);
    }

    Texture2D<float4> sbBakeTex = ResourceDescriptorHeap[uSrvHeapFrameBase + 8200u];
    const float4 b00 = sbBakeTex.Load(int3(int(ringOffX + qx),      int(qy),      0));
    const float4 b10 = sbBakeTex.Load(int3(int(ringOffX + qx + 1u), int(qy),      0));
    const float4 b01 = sbBakeTex.Load(int3(int(ringOffX + qx),      int(qy + 1u), 0));
    const float4 b11 = sbBakeTex.Load(int3(int(ringOffX + qx + 1u), int(qy + 1u), 0));

    float z00 = b00.x;
    float z10 = b10.x;
    float z01 = b01.x;
    float z11 = b11.x;
    if (z00 < -5e5f || z10 < -5e5f || z01 < -5e5f || z11 < -5e5f)
    {
        return false;
    }

    float l00 = b00.y;
    float l10 = b10.y;
    float l01 = b01.y;
    float l11 = b11.y;
    const float qMinZ = min(min(z00, z10), min(z01, z11));
    const float qMaxZ = max(max(z00, z10), max(z01, z11));
    if ((qMaxZ - qMinZ) > 0.48f)
    {
        // Only apply Wall-Intersection Extension for near-vertical curbs/planters/steps (0.48..1.25m).
        // Natural hills & sloped beaches stay 100% continuous watertight (slopeFade sinks snow cleanly into rock).
        if ((qMaxZ - qMinZ) > 1.25f)
        {
            return false;
        }
        float lLow = -0.065f;
        if (z00 <= qMinZ + 0.38f) { lLow = max(lLow, l00); }
        if (z10 <= qMinZ + 0.38f) { lLow = max(lLow, l10); }
        if (z01 <= qMinZ + 0.38f) { lLow = max(lLow, l01); }
        if (z11 <= qMinZ + 0.38f) { lLow = max(lLow, l11); }
        const float wallExtLift = (lLow > -0.055f) ? clamp(lLow * 1.06f, -0.055f, 0.30f) : lLow;
        if (z00 > qMinZ + 0.38f) { z00 = qMinZ; l00 = wallExtLift; }
        if (z10 > qMinZ + 0.38f) { z10 = qMinZ; l10 = wallExtLift; }
        if (z01 > qMinZ + 0.38f) { z01 = qMinZ; l01 = wallExtLift; }
        if (z11 > qMinZ + 0.38f) { z11 = qMinZ; l11 = wallExtLift; }
    }
    // Only cull quads once ALL 4 corners are deeply buried (> 5.5cm) below the ground surface
    // so every thinning snow edge terminates strictly via sub-pixel Z-buffer intersection.
    if (max(max(l00, l10), max(l01, l11)) <= -0.055f)
    {
        return false;
    }

    const float2 xy00 = gridOrig + float2(float(qx),      float(qy))      * stepM;
    const float2 xy10 = gridOrig + float2(float(qx + 1u), float(qy))      * stepM;
    const float2 xy01 = gridOrig + float2(float(qx),      float(qy + 1u)) * stepM;
    const float2 xy11 = gridOrig + float2(float(qx + 1u), float(qy + 1u)) * stepM;

    const bool useCamRel = ((uPassModeAndFlags & 524288u) != 0u);
    const float3 camOrig = useCamRel ? uFrameCameraOriginAndTime.xyz : float3(0.0f, 0.0f, 0.0f);

    // Fast homogeneous clip-space frustum cull (exact even across w=0 plane with 4% NDC margin)
    const float4 c00 = mul(uUnjitteredViewProj, float4(float3(xy00.x, xy00.y, z00 + l00) - camOrig, 1.0f));
    const float4 c10 = mul(uUnjitteredViewProj, float4(float3(xy10.x, xy10.y, z10 + l10) - camOrig, 1.0f));
    const float4 c01 = mul(uUnjitteredViewProj, float4(float3(xy01.x, xy01.y, z01 + l01) - camOrig, 1.0f));
    const float4 c11 = mul(uUnjitteredViewProj, float4(float3(xy11.x, xy11.y, z11 + l11) - camOrig, 1.0f));
    const bool allBehind = (c00.w <= 0.01f && c10.w <= 0.01f && c01.w <= 0.01f && c11.w <= 0.01f);
    const bool allLeft   = (c00.x < -c00.w * 1.04f && c10.x < -c10.w * 1.04f && c01.x < -c01.w * 1.04f && c11.x < -c11.w * 1.04f);
    const bool allRight  = (c00.x >  c00.w * 1.04f && c10.x >  c10.w * 1.04f && c01.x >  c01.w * 1.04f && c11.x >  c11.w * 1.04f);
    const bool allBottom = (c00.y < -c00.w * 1.04f && c10.y < -c10.w * 1.04f && c01.y < -c01.w * 1.04f && c11.y < -c11.w * 1.04f);
    const bool allTop    = (c00.y >  c00.w * 1.04f && c10.y >  c10.w * 1.04f && c01.y >  c01.w * 1.04f && c11.y >  c11.w * 1.04f);
    if (allBehind || allLeft || allRight || allBottom || allTop)
    {
        return false;
    }

    static const uint kCornerIdx[6] = { 0u, 1u, 2u, 1u, 3u, 2u };
    const uint cIdx = kCornerIdx[vertexId % 6u];
    const float2 myXY   = (cIdx == 0u) ? xy00 : ((cIdx == 1u) ? xy10 : ((cIdx == 2u) ? xy01 : xy11));
    const float myBaseZ = (cIdx == 0u) ? z00  : ((cIdx == 1u) ? z10  : ((cIdx == 2u) ? z01  : z11));
    const float myLift  = (cIdx == 0u) ? l00  : ((cIdx == 1u) ? l10  : ((cIdx == 2u) ? l01  : l11));
    float finalZ = myBaseZ + myLift;

    const uint vx = qx + ((cIdx == 1u || cIdx == 3u) ? 1u : 0u);
    const uint vy = qy + ((cIdx == 2u || cIdx == 3u) ? 1u : 0u);

    // Watertight Ring 0 -> Ring 1 perimeter T-junction stitch along exact +-9.0m border (2 L1-cached Loads)
    if (!isRing1)
    {
        const bool onBorderX = (vx == 0u || vx == kSbBakeR0Cells);
        const bool onBorderY = (vy == 0u || vy == kSbBakeR0Cells);
        if (onBorderY && (vx % 3u) != 0u)
        {
            const uint baseVx = vx - (vx % 3u);
            const float t = float(vx % 3u) * (1.0f / 3.0f);
            const float4 bA = sbBakeTex.Load(int3(int(baseVx),      int(vy), 0));
            const float4 bB = sbBakeTex.Load(int3(int(baseVx + 3u), int(vy), 0));
            if (bA.x > -5e5f && bB.x > -5e5f && abs(bA.x - bB.x) <= 0.48f)
            {
                finalZ = lerp(bA.z, bB.z, t);
            }
        }
        else if (onBorderX && (vy % 3u) != 0u)
        {
            const uint baseVy = vy - (vy % 3u);
            const float t = float(vy % 3u) * (1.0f / 3.0f);
            const float4 bA = sbBakeTex.Load(int3(int(vx), int(baseVy),      0));
            const float4 bB = sbBakeTex.Load(int3(int(vx), int(baseVy + 3u), 0));
            if (bA.x > -5e5f && bB.x > -5e5f && abs(bA.x - bB.x) <= 0.48f)
            {
                finalZ = lerp(bA.z, bB.z, t);
            }
        }
    }

    // Smooth vertex normal from 4 L1-cached neighbor loads in the baked grid (zero shelter re-sampling!)
    const int vxI = int(vx);
    const int vyI = int(vy);
    const int maxI = int(maxGrid);
    const int xP = min(vxI + 1, maxI);
    const int xN = max(vxI - 1, 0);
    const int yP = min(vyI + 1, maxI);
    const int yN = max(vyI - 1, 0);
    const float4 bPx = sbBakeTex.Load(int3(int(ringOffX) + xP, vyI, 0));
    const float4 bNx = sbBakeTex.Load(int3(int(ringOffX) + xN, vyI, 0));
    const float4 bPy = sbBakeTex.Load(int3(int(ringOffX) + vxI, yP, 0));
    const float4 bNy = sbBakeTex.Load(int3(int(ringOffX) + vxI, yN, 0));
    const float hC = finalZ;
    const float hPx = (bPx.x > -5e5f && abs(bPx.x - myBaseZ) <= 0.48f) ? bPx.z : hC;
    const float hNx = (bNx.x > -5e5f && abs(bNx.x - myBaseZ) <= 0.48f) ? bNx.z : hC;
    const float hPy = (bPy.x > -5e5f && abs(bPy.x - myBaseZ) <= 0.48f) ? bPy.z : hC;
    const float hNy = (bNy.x > -5e5f && abs(bNy.x - myBaseZ) <= 0.48f) ? bNy.z : hC;
    const float invSpanX = rcp(max(float(xP - xN) * stepM, stepM));
    const float invSpanY = rcp(max(float(yP - yN) * stepM, stepM));

    precise float3 worldPosAbs = float3(myXY.x, myXY.y, finalZ);
    precise float3 worldPos = useCamRel ? (worldPosAbs - uFrameCameraOriginAndTime.xyz) : worldPosAbs;
    precise float4 posCS = mul(uUnjitteredViewProj, float4(worldPos, 1.0f));

    outWorldCamRel = worldPos;
    outPosCS = posCS;
    outNormalWS = normalize(float3(-(hPx - hNx) * invSpanX, -(hPy - hNy) * invSpanY, 1.0f));
    outMyXY = myXY;
    return true;
}
)";
    }
} // namespace firedodo_d3d12_cutover
