// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_weather_precip.cpp
 * @brief Native D3D12 512x512 top-down shelter heightmap and procedural GPU rain/snow pass.
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_weather_precip.h"
#include "firedodo_d3d12_dxr_air_light_internal.h"
#include "firedodo_d3d12_water_ocean.h"
#include "firedodo_d3d12_weather_snow_trails.h"
#include "firedodo_weather_audio.h"
#include "firedodo_d3d12_nextgen_targets_internal.h"
#include "firedodo_d3d12_pipelines_internal.h"
#include "firedodo_d3d12_pso_library_internal.h"
#include "lldir.h"
#include "llimage.h"
#include "llimagepng.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <functional>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace firedodo_d3d12_cutover
{
    const char* firedodoGetNativeWeatherShelterHlsl() noexcept
    {
        static const char* const kNativeWeatherShelterHlsl = R"(
cbuffer WeatherShelterRootCB : register(b0)
{
    row_major float4x4 uMvp;
};

struct VSShelterIn
{
    float3 position : POSITION;
};

float4 VSShelterDepth(VSShelterIn input) : SV_Position
{
    return mul(uMvp, float4(input.position, 1.0f));
}
)";
        return kNativeWeatherShelterHlsl;
    }

    const char* firedodoGetNativeWeatherShelterMergeHlsl() noexcept
    {
        static const char* const kNativeWeatherShelterMergeHlsl = R"(
cbuffer ShelterMergeCB : register(b0)
{
    row_major float4x4 uMainViewProj;
    float4 uAnchorAndTopZ;      // xy=curSnapXY, z=curTopZ, w=deltaTopZOverRange ((curTopZ - prevTopZ) / rangeZ)
    float4 uCamOriginAndRangeZ; // xyz=camOriginWorld, w=rangeZ (192.0)
    int4   uShiftAndFlags;      // xy=prevTexShiftXY, z=resetPrev (0/1), w=shelterDim (512)
};

Texture2D<float>   gFreshShelterDepth : register(t0);
Texture2D<float>   gPrevMergedShelter : register(t1);
RWTexture2D<float> gCurrMergedShelter : register(u0);

[numthreads(8, 8, 1)]
void CSWeatherShelterMerge(uint3 dtid : SV_DispatchThreadID)
{
    const int dim = max(uShiftAndFlags.w, 1);
    if (int(dtid.x) >= dim || int(dtid.y) >= dim)
    {
        return;
    }

    const float freshD = gFreshShelterDepth.Load(int3(int2(dtid.xy), 0));
    if (uShiftAndFlags.z != 0)
    {
        gCurrMergedShelter[dtid.xy] = freshD;
        return;
    }

    const int2 prevTex = int2(dtid.xy) + uShiftAndFlags.xy;
    if (prevTex.x < 0 || prevTex.x >= dim || prevTex.y < 0 || prevTex.y >= dim)
    {
        gCurrMergedShelter[dtid.xy] = freshD;
        return;
    }

    const float prevRawD = gPrevMergedShelter.Load(int3(prevTex, 0));
    if (prevRawD <= 0.0001f || prevRawD >= 0.9990f)
    {
        gCurrMergedShelter[dtid.xy] = freshD;
        return;
    }

    const float reprojPrevD = prevRawD + uAnchorAndTopZ.w;
    if (reprojPrevD <= 0.0001f || reprojPrevD >= 0.9990f)
    {
        gCurrMergedShelter[dtid.xy] = freshD;
        return;
    }

    // If fresh geometry is at or higher than the previous surface, accept fresh immediately.
    if (freshD <= reprojPrevD + 0.0005f)
    {
        gCurrMergedShelter[dtid.xy] = freshD;
        return;
    }

    // Previous shelter map recorded a higher surface (e.g. a roof overhead while looking down
    // or ground outside the zoomed-in frustum). Only evict it if its exact 3D world point is
    // clearly inside the current main camera frustum (meaning the player is looking directly at
    // where the deleted/moved object used to be).
    const float invDim = rcp(float(dim));
    const float2 sUv = (float2(dtid.xy) + 0.5f) * invDim;
    const float worldX = uAnchorAndTopZ.x + (sUv.x - 0.5f) * 64.0f;
    const float worldY = uAnchorAndTopZ.y + (0.5f - sUv.y) * 64.0f;
    const float prevWorldZ = uAnchorAndTopZ.z - reprojPrevD * uCamOriginAndRangeZ.w;
    const float3 prevCamRel = float3(worldX, worldY, prevWorldZ) - uCamOriginAndRangeZ.xyz;
    const float4 clipP = mul(uMainViewProj, float4(prevCamRel, 1.0f));
    const bool clearlyInViewFrustum =
        (clipP.w > 2.0f && clipP.w < 42.0f &&
         abs(clipP.x) < clipP.w * 0.80f &&
         abs(clipP.y) < clipP.w * 0.80f);

    gCurrMergedShelter[dtid.xy] = clearlyInViewFrustum ? freshD : reprojPrevD;
}

// The roofs further away (firedodo_weather_roofs.h): lays one square, seen from above, into the map around the camera.
// That map holds heights in the region, and where nothing is known one that is far below everything. Here
// uAnchorAndTopZ.xy is the south-west corner of the square, uShiftAndFlags.xy that corner in the map, z = 1: the map
// holds another place there, w: texels of a square, half a metre each.
[numthreads(8, 8, 1)]
void CSWeatherRoofsAround(uint3 dtid : SV_DispatchThreadID)
{
    const float d = gFreshShelterDepth.Load(int3(int2(dtid.xy), 0));
    float z = (d >= 0.9990f) ? -10000.0f : (uAnchorAndTopZ.z - d * uCamOriginAndRangeZ.w);
    // The south comes first in the map and last in the picture.
    const int2 inSquare = int2(int(dtid.x), uShiftAndFlags.w - 1 - int(dtid.y));
    const int2 at = uShiftAndFlags.xy + inSquare;
    const float before = gCurrMergedShelter[at];
    if (uShiftAndFlags.z == 0 && before > z + 0.1f)
    {
        // As above: a roof stays while it is out of view, and goes when it is not there although it should be seen.
        const float3 place = float3(uAnchorAndTopZ.xy + (float2(inSquare) + 0.5f) * 0.5f, before);
        const float4 clipP = mul(uMainViewProj, float4(place - uCamOriginAndRangeZ.xyz, 1.0f));
        const bool inView = clipP.w > 2.0f && clipP.w < 150.0f &&
            abs(clipP.x) < clipP.w * 0.80f && abs(clipP.y) < clipP.w * 0.80f;
        z = inView ? z : before;
    }
    gCurrMergedShelter[at] = z;
}
)";
        return kNativeWeatherShelterMergeHlsl;
    }

    // The bed of the sea where it is made of things (firedodo_weather_sea_bed.h): draws one of them from straight above.
    const char* firedodoGetNativeSeaBedThingHlsl() noexcept
    {
        static const char* const kNativeSeaBedThingHlsl = R"(
cbuffer SeaBedThingCB : register(b0)
{
    row_major float4x4 uFromAbove;
    float uHides;      // how much of what is behind it the thing hides where its texture is whole
    float uLeast;      // what hides less than this is not there
    float uLeastAbove; // the same above the water
    float uWater;      // the resting water, as a depth of this picture
};

Texture2D<float4> gTexture : register(t0);
SamplerState      sWrap    : register(s0);

struct SeaBedThing
{
    float4 at    : SV_Position;
    float2 uv    : TEXCOORD0;
    float  hides : TEXCOORD1;
};

SeaBedThing VSSeaBedThing(float3 position : POSITION, float2 uv : TEXCOORD0, float4 color : COLOR0)
{
    SeaBedThing o;
    o.at = mul(uFromAbove, float4(position, 1.0f));
    o.uv = uv;
    o.hides = color.a * uHides;
    return o;
}

void PSSeaBedThing(SeaBedThing input)
{
    clip(gTexture.Sample(sWrap, input.uv).a * input.hides - (input.at.z < uWater ? uLeastAbove : uLeast));
}
)";
        return kNativeSeaBedThingHlsl;
    }

    // Lays one square of 128 m of them into the map around the camera.
    const char* firedodoGetNativeSeaBedSquareHlsl() noexcept
    {
        static const char* const kNativeSeaBedSquareHlsl = R"(
cbuffer SeaBedSquareCB : register(b0)
{
    row_major float4x4 uViewProj; // of the viewer's picture, for places counted from the camera
    float4 uSquare;               // xy = south-west corner from the camera (m), z = where its picture begins, w = the camera (region z)
    int4   uSpot;                 // xy = that corner in the map, z = 1: the map says something of this place already
};

Texture2D<float>   gPicture : register(t0); // a metre a texel and 8 m deep: 128 to a side, and two more around them
RWTexture2D<float> gThings  : register(u0); // heights in the region, -10000 where there is nothing

groupshared float gsHeight[144];
groupshared float gsLow[100];

[numthreads(8, 8, 1)]
void CSSeaBedSquare(uint3 id : SV_DispatchThreadID, uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID, uint index : SV_GroupIndex)
{
    uint i, n;
    for (i = index; i < 144u; i += 64u)
    {
        const float depth = gPicture.Load(int3(int2(group.xy * 8u) + int2(i % 12u, i / 12u), 0));
        gsHeight[i] = (depth >= 0.9999f) ? -10000.0f : (uSquare.z - 8.0f * depth);
    }
    GroupMemoryBarrierWithGroupSync();
    // What is narrower than 3 m does not stop a wave. The lowest height within a metre takes away posts, walls and
    // footbridges, and then the highest of those gives back what was wide enough.
    for (i = index; i < 100u; i += 64u)
    {
        float low = 1.0e6f;
        for (n = 0u; n < 9u; ++n)
        {
            low = min(low, gsHeight[(i / 10u + n / 3u) * 12u + i % 10u + n % 3u]);
        }
        gsLow[i] = low;
    }
    GroupMemoryBarrierWithGroupSync();
    float z = -10000.0f;
    for (n = 0u; n < 9u; ++n)
    {
        z = max(z, gsLow[(thread.y + n / 3u) * 10u + thread.x + n % 3u]);
    }

    // The south comes first in the map and last in the picture.
    const int2 inSquare = int2(int(id.x), 127 - int(id.y));
    const float before = gThings[uSpot.xy + inSquare];
    if (uSpot.z != 0 && before > z + 0.1f)
    {
        // A thing stays while it is out of view, and goes when it is not there although it should be seen.
        const float3 place = float3(uSquare.xy + float2(inSquare) + 0.5f, before - uSquare.w);
        const float4 clipP = mul(uViewProj, float4(place, 1.0f));
        const bool inView = clipP.w > 2.0f && abs(clipP.x) < clipP.w * 0.80f && abs(clipP.y) < clipP.w * 0.80f;
        z = inView ? z : before;
    }
    gThings[uSpot.xy + inSquare] = z;
}
)";
        return kNativeSeaBedSquareHlsl;
    }

    // The land under the waves (SRV 8255u): the ground of the region, raised to the things that lie in the sea, and how much
    // those things rise from place to place
    const char* firedodoGetNativeSeaLandHlsl() noexcept
    {
        static const char* const kNativeSeaLandHlsl = R"(
// Places are counted in metres over the whole grid of regions.
cbuffer SeaLandCB : register(b0)
{
    int4  uMaps[2]; // xy = south-west corner, z = how many metres a texel is wide
    int2  uFirst;   // south-west corner of the 8 x 8 squares around the camera
    uint2 uHolding; // a bit for each of them that has things in it
    float uWaterZ;  // the resting water
};

Texture2D<float>        gThings : register(t0); // one height for each metre
Texture2DArray<float>   gGround : register(t1);
RWTexture2DArray<float> gLand   : register(u0); // 0 and 1: the heights, 2 and 3: how much the things of map 0 rise

// The height of what lies at a place, far below everything where nothing is known of it
float thingAt(int2 at)
{
    const uint square = uint((at.x >> 7) & 7) + 8u * uint((at.y >> 7) & 7);
    const uint bits = (square < 32u) ? uHolding.x : uHolding.y;
    const bool isKnown = all(at >= uFirst) && all(at < uFirst + 1024) && ((bits >> (square & 31u)) & 1u) != 0u;
    return isKnown ? gThings.Load(int3(at & 1023, 0)) : -10000.0f;
}

// How much a beach rises for each metre along one way: the mean of the steps from metre to metre within 4 m of a place on
// it. Out in the water it ends high above the ground or above something else, and a quay may stand on it. That is one step
// among many, and after the first round what is far from the others hardly counts. It is 0 where no beach is at the water.
float beachRises(int2 place, int2 way)
{
    float rises = 0.0f;
    [loop] for (int i = (abs(thingAt(place) - uWaterZ) < 2.0f) ? 0 : 3; i < 3; ++i)
    {
        float2 sum = float2(0.0f, 1e-3f);
        [loop] for (int aside = -2; aside <= 2; aside += 2)
        {
            float before = thingAt(place + aside * way.yx - 4 * way);
            [loop] for (int along = -3; along <= 4; ++along)
            {
                const float high = thingAt(place + aside * way.yx + along * way);
                const float off = (i == 0) ? 0.0f : (high - before - rises) / 0.15f;
                const float counts = (min(high, before) > -9000.0f) ? 1.0f / (1.0f + off * off) : 0.0f;
                sum += counts * float2(high - before, 1.0f);
                before = high;
            }
        }
        rises = sum.x / sum.y;
    }
    return rises;
}

[numthreads(8, 8, 1)]
void CSSeaLand(uint3 id : SV_DispatchThreadID)
{
    const int side = uMaps[id.z].z;
    const int2 corner = uMaps[id.z].xy + side * int2(id.xy);
    float z = gGround.Load(int4(int3(id), 0));
    if (all(corner + side >= uFirst) && all(corner <= uFirst + 1024))
    {
        // The highest of its own places and of those around it. Between two corners of the grid the water is a straight
        // line, which must not cut through the edge of what lies under it. A quay or a hull does not count beside itself:
        // the waves go all the way up to it.
        [loop] for (int y = -1; y <= side; ++y)
        {
            [loop] for (int x = -1; x <= side; ++x)
            {
                const float thing = thingAt(corner + int2(x, y));
                const bool beside = min(x, y) < 0 || max(x, y) >= side;
                z = (beside && thing >= uWaterZ) ? z : max(z, thing);
            }
        }
    }
    gLand[id] = z;
    if (id.z == 0u)
    {
        gLand[uint3(id.xy, 2u)] = beachRises(corner, int2(1, 0));
        gLand[uint3(id.xy, 3u)] = beachRises(corner, int2(0, 1));
    }
}
)";
        return kNativeSeaLandHlsl;
    }

    const char* firedodoGetNativeWeatherShelterAudioProbeHlsl() noexcept
    {
        static const char* const kNativeWeatherShelterAudioProbeHlsl = R"(
cbuffer ShelterAudioProbeCB : register(b0)
{
    int4   uCamTexAndDim; // xy=camTexXY, z=shelterDim(512), w=0
    float4 uHeightParams; // x=camZ, y=topZ, z=rangeZ(128), w=0
};

Texture2D<float>    gShelterDepth : register(t0);
RWByteAddressBuffer gAudioStats   : register(u0);

[numthreads(1, 1, 1)]
void CSWeatherShelterAudioProbe(uint3 dtid : SV_DispatchThreadID)
{
    const int maxC = max(uCamTexAndDim.z - 1, 0);
    const int cx = clamp(uCamTexAndDim.x, 0, maxC);
    const int cy = clamp(uCamTexAndDim.y, 0, maxC);
    const float camZ = uHeightParams.x;
    const float topZ = uHeightParams.y;
    const float rangeZ = uHeightParams.z;

    uint centerHits = 0u;
    float minClearance = 32.0f;
    [loop]
    for (int dy = -1; dy <= 1; ++dy)
    {
        [loop]
        for (int dx = -1; dx <= 1; ++dx)
        {
            const int2 p = clamp(int2(cx + dx, cy + dy), int2(0, 0), int2(maxC, maxC));
            const float d = gShelterDepth.Load(int3(p, 0));
            if (d > 0.0001f && d < 0.9995f)
            {
                const float roofZ = topZ - d * rangeZ;
                if (roofZ > camZ + 0.35f)
                {
                    ++centerHits;
                    minClearance = min(minClearance, roofZ - camZ);
                }
            }
        }
    }

    uint encHits = 0u;
    [loop]
    for (int gy = -4; gy <= 4; ++gy)
    {
        [loop]
        for (int gx = -4; gx <= 4; ++gx)
        {
            const int2 p = clamp(int2(cx + gx * 8, cy + gy * 8), int2(0, 0), int2(maxC, maxC));
            const float d = gShelterDepth.Load(int3(p, 0));
            if (d > 0.0001f && d < 0.9995f)
            {
                const float roofZ = topZ - d * rangeZ;
                if (roofZ > camZ + 0.35f)
                {
                    ++encHits;
                }
            }
        }
    }

    const float uRoof = float(centerHits) * (1.0f / 9.0f);
    const float enc = float(encHits) * (1.0f / 81.0f);
    const float rDist = clamp(minClearance, 0.5f, 32.0f);
    gAudioStats.Store4(0u, uint4(asuint(uRoof), asuint(enc), asuint(rDist), 1u));
}
)";
        return kNativeWeatherShelterAudioProbeHlsl;
    }

    const char* firedodoGetNativeWeatherSkyOpennessHlsl() noexcept
    {
        static const char* const kNativeWeatherSkyOpennessHlsl = R"(
cbuffer ShelterMergeCB : register(b0)
{
    row_major float4x4 uMainViewProj;
    float4 uAnchorAndTopZ;      // xy=middle, z=top
    float4 uCamOriginAndRangeZ; // w=rangeZ
    int4   uShiftAndFlags;      // z=1: the roofs further away are known, w=shelterDim
};

Texture2D<float>   gRoofs : register(t0);
Texture2D<float>   gRoofsAround : register(t1); // heights in the region, half a metre apart (CSWeatherRoofsAround)
RWTexture2D<float> gSkyOpenness : register(u0); // mip 1 of the same map

static const int kSteps = 32;
static const float kStepM = 0.4f;
static const float kAll = 625.0f; // the weights of all 81 places added up

// Height of what is highest at one of the places around, from the bottom of the map, or -1 where there is nothing.
// isFar: in the coarse map, where the places are half a metre apart and not three eighths
float roofAt(bool isFar, int2 middle, int x, int y)
{
    if (isFar)
    {
        const float z = gRoofsAround.Load(int3((middle + int2(x, y)) & 511, 0)) - uAnchorAndTopZ.z + uCamOriginAndRangeZ.w;
        return (z < 0.0f) ? -1.0f : min(z, uCamOriginAndRangeZ.w);
    }
    const int last = uShiftAndFlags.w - 1;
    const float d = gRoofs.Load(int3(clamp(middle + int2(x, y) * 3, int2(0, 0), int2(last, last)), 0));
    return (d >= 0.9990f) ? -1.0f : ((1.0f - d) * uCamOriginAndRangeZ.w);
}

float weightOf(int x, int y)
{
    return float((5 - abs(x)) * (5 - abs(y)));
}

int stepOf(float highest, float z)
{
    return (z < 0.0f) ? kSteps : min(int((highest - z) / kStepM), kSteps - 1);
}

// The layer between two steps. x: how far below the top of the map it lies at the middle. A slope is followed.
// y: how far below that one has to be to be under it. That is more in the crown of a tree than under a flat ceiling.
// z: how much it rises from one place to the next, both ways added
float3 layerAt(bool isFar, int2 middle, float highest, int2 steps)
{
    float n = 0.0f;
    float3 at = float3(0.0f, 0.0f, 0.0f);
    float3 flatSq = float3(0.0f, 0.0f, 0.0f); // xx, yy, xy
    float3 withZ = float3(0.0f, 0.0f, 0.0f);  // xz, yz, zz
    int x, y;
    [loop]
    for (y = -4; y <= 4; ++y)
    {
        [loop]
        for (x = -4; x <= 4; ++x)
        {
            const float z = roofAt(isFar, middle, x, y);
            const int i = stepOf(highest, z);
            if (i >= steps.x && i < steps.y)
            {
                const float w = weightOf(x, y);
                const float3 p = float3(float(x), float(y), highest - z);
                n += w;
                at += w * p;
                flatSq += w * float3(p.x * p.x, p.y * p.y, p.x * p.y);
                withZ += w * p * p.z;
            }
        }
    }
    n = max(n, 1.0f);
    at /= n;
    flatSq = flatSq / n - float3(at.x * at.x, at.y * at.y, at.x * at.y) + float3(0.05f, 0.05f, 0.0f);
    withZ = withZ / n - at * at.z;
    const float2 slope = clamp(
        float2(withZ.x * flatSq.y - withZ.y * flatSq.z, withZ.y * flatSq.x - withZ.x * flatSq.z) *
            rcp(max(flatSq.x * flatSq.y - flatSq.z * flatSq.z, 1e-4f)),
        float2(-1.0f, -1.0f), float2(1.0f, 1.0f));
    const float below = max(at.z - dot(slope, at.xy), 0.0f);
    const float uneven = sqrt(max(
        withZ.z - 2.0f * dot(slope, withZ.xy) + slope.x * slope.x * flatSq.x + slope.y * slope.y * flatSq.y +
            2.0f * slope.x * slope.y * flatSq.z, 0.0f));
    return float3(uCamOriginAndRangeZ.w - highest + below, clamp(0.25f + 2.5f * uneven, 0.0f, 4.0f), abs(slope.x) + abs(slope.y));
}

// Three whole numbers in one float, which holds every whole number up to 2^24: how much of the surroundings the layer
// and all above it cover, how far down it lies and how far below it one has to be
float packLayer(int2 middle, float highest, int2 steps, float covered)
{
    if (steps.x >= steps.y)
    {
        return 0.0f;
    }
    const float3 layer = layerAt(false, middle, highest, steps);
    return float(
        (uint(saturate(covered / kAll) * 63.0f + 0.5f) << 18u) |
        (uint(saturate(layer.x / uCamOriginAndRangeZ.w) * 4095.0f + 0.5f) << 6u) |
        uint(layer.y * (63.0f / 4.0f) + 0.5f));
}

// Where one is under a layer of the coarse map, in quarters of a metre down from 48 m above the camera. The camera's
// height goes in halves here, so these are the same heights in the region wherever it is. 0: it lies too far down.
// The places are 2 m apart, so on a slope the next one lies higher, and the slope must not count as a roof over itself.
uint underFarLayer(int2 middle, float highest, int2 steps)
{
    const float3 layer = layerAt(true, middle, highest, steps);
    const float quarters = ceil((layer.x + layer.y + 2.2f * layer.z - 48.0f) * 4.0f - 0.1f);
    return (quarters > 511.0f) ? 0u : uint(max(quarters, 1.0f));
}

// A layer that covers only a part, with room below it in the number for one that covers all
uint packFarLayer(int2 middle, float highest, int2 steps, float covered)
{
    const uint under = underFarLayer(middle, highest, steps);
    return (under == 0u) ? 0u : ((uint(saturate(covered / kAll) * 63.0f + 0.5f) << 18u) | (under << 9u));
}

struct Layers
{
    float highest;
    int2 lowest;    // x: first step, y: the step after the last one
    int2 above;
    int2 low;
    float3 covered; // by the lowest, by the one above it and by the low part of the lowest, and all that lies over them
};

// What is highest around a place is put in layers with at least a metre of air between them: a roof and the ground
// beside it, or a high roof, a low one and a tree. When there is less air than that in the lowest layer, as under a
// pier on a beach, the low part is what lies over that air.
Layers findLayers(bool isFar, int2 middle)
{
    Layers found;
    found.highest = -1.0f;
    found.lowest = int2(0, 0);
    found.above = int2(0, 0);
    found.low = int2(0, 0);
    found.covered = float3(0.0f, 0.0f, 0.0f);
    int x, y, i;
    [loop]
    for (y = -4; y <= 4; ++y)
    {
        [loop]
        for (x = -4; x <= 4; ++x)
        {
            found.highest = max(found.highest, roofAt(isFar, middle, x, y));
        }
    }

    float share[33];
    [unroll]
    for (i = 0; i <= kSteps; ++i)
    {
        share[i] = 0.0f;
    }
    [loop]
    for (y = -4; y <= 4; ++y)
    {
        [loop]
        for (x = -4; x <= 4; ++x)
        {
            share[stepOf(found.highest, roofAt(isFar, middle, x, y))] += weightOf(x, y);
        }
    }

    int empty = 0;
    [loop]
    for (i = 0; i < kSteps; ++i)
    {
        if (share[i] > 0.0f)
        {
            if (empty >= 3)
            {
                found.above = found.lowest;
                found.covered.y = found.covered.x;
                found.lowest.x = i;
                found.low = int2(0, 0);
            }
            else if (empty >= 1)
            {
                found.low = found.lowest;
                found.covered.z = found.covered.x;
            }
            found.lowest.y = i + 1;
            found.covered.x += share[i];
            empty = 0;
        }
        else
        {
            ++empty;
        }
    }
    return found;
}

// How much of the sky a place does not see. For every half metre near the camera the lowest layer within 1.5 m and the
// one above it are kept, side by side, and the low part of the lowest one below them. 0: there is none.
// In the last quarter of the map every place stands for 2 m, up to 128 m away. It holds two layers in one number: the
// lowest one, if it covers everything there, and what lies over it. firedodoEvalSkyAndRoof reads them all.
[numthreads(8, 8, 1)]
void CSWeatherSkyOpenness(uint3 dtid : SV_DispatchThreadID)
{
    const int2 quarter = int2(uShiftAndFlags.w >> 2, 0);
    const int2 middle = int2(dtid.xy) * 4 + 2;
    const Layers near = findLayers(false, middle);
    gSkyOpenness[int2(dtid.xy)] = packLayer(middle, near.highest, near.lowest, near.covered.x);
    gSkyOpenness[int2(dtid.xy) + quarter.xy] = packLayer(middle, near.highest, near.above, near.covered.y);
    gSkyOpenness[int2(dtid.xy) + quarter.yx] = packLayer(middle, near.highest, near.low, near.covered.z);

    uint both = 0u;
    if (uShiftAndFlags.z != 0)
    {
        // The places lie at even metres in the region, so they stay where they are when the camera moves.
        const int2 there = (int2(floor((uAnchorAndTopZ.xy + 0.03f) * 0.5f)) + int2(dtid.xy) - 64) * 4;
        const Layers found = findLayers(true, there);
        const bool overAll = found.covered.x > 0.97f * kAll;
        if (found.above.y > found.above.x)
        {
            both = packFarLayer(there, found.highest, found.above, found.covered.y);
        }
        else if (overAll && found.low.y > found.low.x)
        {
            both = packFarLayer(there, found.highest, found.low, found.covered.z);
        }
        else if (!overAll && found.lowest.y > found.lowest.x)
        {
            both = packFarLayer(there, found.highest, found.lowest, found.covered.x);
        }
        if (overAll)
        {
            both |= underFarLayer(there, found.highest, found.lowest);
        }
    }
    gSkyOpenness[int2(dtid.xy) + quarter.xx] = float(both);
}
)";
        return kNativeWeatherSkyOpennessHlsl;
    }

    const char* firedodoGetNativeWeatherPrecipHlsl() noexcept
    {
        static const std::string sNativeWeatherPrecipHlsl = std::string(R"(
cbuffer WeatherPrecipRootCB : register(b0)
{
    row_major float4x4 uViewProj;
    float4 uCamOriginAndTime;    // xyz=camWorldPos, w=weatherTimeSec
    float4 uWindAndFall;         // xy=windXY(m/s), z=baseRainFallSpeed(m/s), w=rainIntensity(0..1)
    float4 uRainTintAndSize;     // rgb=linear HDR tint, w=dropSizeScale
    float4 uCamVelAndShutter;    // xyz=camVelocity(m/s), w=shutterTime(s)
    float4 uBoxSizeAndNearFade;  // xyz=boxSize(m), w=nearFadeM
    float4 uSnowParams;          // x=snowIntensity(0..1), y=snowSwirl(0..1), z=snowFallSpeed(m/s), w=rainInstanceCount
    float4 uShelterParams;       // x=shelterSnapX, y=shelterSnapY, z=shelterTopWorldZ, w=shelterRangeZ
    float4 uFrontOriginAndDir;   // xy=frontOriginXY, zw=frontDirXY
    float4 uFrontStateAndFlags;  // x=frontPosAlongDir, y=frontHalfWidth, z=flags(bit0=shelter,bit1=front), w=totalCount
    float4 uViewportInvAndRevZ;  // xy=1/targetDims, z=reverseZ(0/1), w=waterHeightZ
    float4 uPrecipDrift;         // xy=integratedWindDriftXY(m), z=integratedRainFallZ(m), w=integratedSnowFallZ(m)
};

Texture2D<float> gShelterDepth : register(t0);
Texture2D<float> gSceneDepth   : register(t1);
Texture2D<float> gSnowAtlas    : register(t2);
SamplerState     sPointClamp   : register(s0);
SamplerState     sLinearClamp  : register(s1);

struct VSPrecipOut
{
    float4 positionCS : SV_Position;
    float2 uv         : TEXCOORD0;
    float  alpha      : TEXCOORD1;
    float  isSnow     : TEXCOORD2;
    float4 snowAtlas  : TEXCOORD3; // xy = 2x2 tile origin (0 or 0.5), z = near-camera bokeh mip bias, w = unused
};

uint wpHashU32(uint x)
{
    x ^= x >> 16u;
    x *= 0x7feb352du;
    x ^= x >> 15u;
    x *= 0x846ca68bu;
    x ^= x >> 16u;
    return x;
}

float4 wpHash4(uint id)
{
    const uint h0 = wpHashU32(id * 4u + 0u);
    const uint h1 = wpHashU32(id * 4u + 1u);
    const uint h2 = wpHashU32(id * 4u + 2u);
    const uint h3 = wpHashU32(id * 4u + 3u);
    return float4(
        float(h0 & 0x00FFFFFFu) * (1.0f / 16777216.0f),
        float(h1 & 0x00FFFFFFu) * (1.0f / 16777216.0f),
        float(h2 & 0x00FFFFFFu) * (1.0f / 16777216.0f),
        float(h3 & 0x00FFFFFFu) * (1.0f / 16777216.0f));
}

float wpHashCell2D(int2 c)
{
    const uint h = wpHashU32(uint(c.x) * 374761393u + wpHashU32(uint(c.y) * 668265263u + 0x9e3779b9u));
    return float(h & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

float wpFrontNoise2D(float2 p)
{
    const int2 i = int2(floor(p));
    const float2 f = frac(p);
    const float2 u = f * f * (3.0f - 2.0f * f);
    const float h00 = wpHashCell2D(i);
    const float h10 = wpHashCell2D(i + int2(1, 0));
    const float h01 = wpHashCell2D(i + int2(0, 1));
    const float h11 = wpHashCell2D(i + int2(1, 1));
    return lerp(lerp(h00, h10, u.x), lerp(h01, h11, u.x), u.y);
}

float wpEvalCoastalFrontWeight(float2 worldXY)
{
    const uint flags = uint(uFrontStateAndFlags.z + 0.5f);
    if ((flags & 2u) == 0u)
    {
        return 1.0f;
    }
    const float2 d = worldXY - uFrontOriginAndDir.xy;
    const float proj = dot(d, uFrontOriginAndDir.zw);
    const float warp = (wpFrontNoise2D(worldXY * 0.008f) - 0.5f) * 60.0f +
                       (wpFrontNoise2D(worldXY * 0.022f + float2(13.7f, 7.1f)) - 0.5f) * 24.0f;
    const float distFromCenter = abs(proj - uFrontStateAndFlags.x + warp);
    const float halfW = max(uFrontStateAndFlags.y, 12.0f);
    const float edgeSoft = max(halfW * 0.85f, 28.0f);
    return 1.0f - smoothstep(max(halfW - edgeSoft, 0.0f), halfW + edgeSoft, distFromCenter);
}

VSPrecipOut VSWeatherPrecip(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
{
    VSPrecipOut o;
    const uint packedCounts = asuint(uFrontStateAndFlags.w);
    const uint rainCount = (packedCounts & 0x7FFFu);
    const uint snowCount = ((packedCounts >> 15u) & 0x7FFFu);
    const uint packedHail = asuint(uSnowParams.w);
    const float hailIntensity = float(packedHail & 0x7FFFu) * (1.0f / 32767.0f);
    const float hailFallZ = float((packedHail >> 15u) & 0x7FFFu) * (20.0f / 32767.0f);
    const bool snowParticle = (instanceId >= rainCount) && (instanceId < (rainCount + snowCount));
    const bool hailParticle = (instanceId >= (rainCount + snowCount));
    const float4 rnd = wpHash4(instanceId + (hailParticle ? 262139u : (snowParticle ? 131071u : 0u)));

    const float3 boxSize = max(uBoxSizeAndNearFade.xyz, float3(4.0f, 4.0f, 4.0f));
    const float t = uCamOriginAndTime.w;
    const float speedJitter = lerp(0.80f, 1.22f, rnd.w);

    float3 dropVel;
    float3 swirlOffset = float3(0.0f, 0.0f, 0.0f);
    if (hailParticle)
    {
        const float hailFall = 8.5f + hailIntensity * 4.0f;
        dropVel = float3(uWindAndFall.x * 0.42f, uWindAndFall.y * 0.42f, -hailFall * speedJitter);
        const float hPhase = t * 4.5f + rnd.x * 6.283185f;
        swirlOffset = float3(sin(hPhase) * 0.04f, cos(hPhase * 1.13f) * 0.04f, 0.0f);
    }
    else if (!snowParticle)
    {
        const float fallSpeed = max(uWindAndFall.z, 2.0f) * speedJitter;
        dropVel = float3(uWindAndFall.x, uWindAndFall.y, -fallSpeed);
    }
    else
    {
        const float snowFall = max(uSnowParams.z, 0.35f) * speedJitter;
        const float swirlStr = saturate(uSnowParams.y);
        // Gentle 3D curl-like sinusoidal drift for snow; aerodynamic drag factor (0.32) keeps snow
        // falling downward at a realistic diagonal slant instead of flying horizontally sideways.
        dropVel = float3(uWindAndFall.x * 0.32f, uWindAndFall.y * 0.32f, -snowFall);
        const float phase = t * lerp(0.75f, 1.55f, rnd.w) + rnd.x * 6.283185f;
        const float swirlAmp = lerp(0.16f, 0.55f, swirlStr);
        swirlOffset = float3(
            sin(phase + rnd.y * 6.283185f) * swirlAmp,
            cos(phase * 0.83f + rnd.z * 6.283185f) * swirlAmp,
            sin(phase * 0.57f) * (swirlAmp * 0.20f));
    }

    // Deterministic world-locked toroidal wrapping around the camera using monotonically integrated drift
    // (wind gusts & preset transitions tilt streaks via dropVel without whipping particles backwards).
    // Hail uses unit wrap multiplier on 20m-periodic hailFallZ so modulo wrapping is 100% seamless.
    const float3 integratedAdv = hailParticle
        ? float3(uPrecipDrift.x * 0.42f, uPrecipDrift.y * 0.42f, -hailFallZ)
        : (!snowParticle
            ? float3(uPrecipDrift.x, uPrecipDrift.y, -uPrecipDrift.z * speedJitter)
            : float3(uPrecipDrift.x * 0.32f, uPrecipDrift.y * 0.32f, -uPrecipDrift.w * speedJitter));
    const float3 worldAdvected = rnd.xyz * boxSize + integratedAdv + swirlOffset;
    const float3 rel = frac((worldAdvected - uCamOriginAndTime.xyz) / boxSize + 0.5f) - 0.5f;
    const float3 posCamRel = rel * boxSize;
    const float3 dropWorldPos = posCamRel + uCamOriginAndTime.xyz;

    // 1. Coastal Squall Front spatial gating (world XY)
    const float frontW = wpEvalCoastalFrontWeight(dropWorldPos.xy);

    // 2. Top-Down Ortho Shelter Map occlusion with wind-slanted roof eave blow-in:
    //    stops rain & snow cleanly inside rooms/under roofs, while strong wind drives slanted drops
    //    a short physical distance (<= 2.5m) beneath high open eaves/overhangs.
    const uint flags = uint(uFrontStateAndFlags.z + 0.5f);
    bool sheltered = false;
    if ((flags & 1u) != 0u && uShelterParams.w > 1.0f)
    {
        const float2 shelterUv = float2(
            (dropWorldPos.x - uShelterParams.x) * (1.0f / 64.0f) + 0.5f,
            0.5f - (dropWorldPos.y - uShelterParams.y) * (1.0f / 64.0f));
        if (shelterUv.x > 0.005f && shelterUv.x < 0.995f && shelterUv.y > 0.005f && shelterUv.y < 0.995f)
        {
            const float shelterDepth = gShelterDepth.SampleLevel(sPointClamp, shelterUv, 0.0f);
            if (shelterDepth < 0.9995f)
            {
                const float roofWorldZ = uShelterParams.z - shelterDepth * uShelterParams.w;
                if (dropWorldPos.z < roofWorldZ - 0.15f)
                {
                    sheltered = true;
                    const float horizVelSq = dot(dropVel.xy, dropVel.xy);
                    const float eaveDropH = roofWorldZ - dropWorldPos.z;
                    if (horizVelSq > 1.0f && eaveDropH > 0.25f)
                    {
                        const float slantT = clamp(eaveDropH / max(-dropVel.z, 1.5f), 0.0f, 1.25f);
                        float2 upwindOff = -dropVel.xy * slantT;
                        const float offLen = length(upwindOff);
                        if (offLen > 2.5f)
                        {
                            upwindOff *= (2.5f / offLen);
                        }
                        const float2 uvUpwind = shelterUv + float2(upwindOff.x * (1.0f / 64.0f), -upwindOff.y * (1.0f / 64.0f));
                        const float2 uvMid = 0.5f * (shelterUv + uvUpwind);
                        if (uvUpwind.x > 0.005f && uvUpwind.x < 0.995f && uvUpwind.y > 0.005f && uvUpwind.y < 0.995f)
                        {
                            const float dUp = gShelterDepth.SampleLevel(sPointClamp, uvUpwind, 0.0f);
                            const float dMid = gShelterDepth.SampleLevel(sPointClamp, uvMid, 0.0f);
                            const float zUp = uShelterParams.z - dUp * uShelterParams.w;
                            const float zMid = uShelterParams.z - dMid * uShelterParams.w;
                            const bool upwindOpen = (dUp >= 0.9995f) || (zUp <= dropWorldPos.z + 0.15f);
                            const bool midOpen = (dMid >= 0.9995f) || (zMid <= dropWorldPos.z + 0.55f);
                            if (upwindOpen && midOpen)
                            {
                                sheltered = false;
                            }
                        }
                    }
                }
            }
        }
    }

    // 3. Waterline clip: falling rain & snow stop cleanly at the ocean/lake surface (never fall underwater)
    if (dropWorldPos.z < uViewportInvAndRevZ.w + 0.04f)
    {
        sheltered = true;
    }

    const float3 edgeDist = 0.5f - abs(rel);
    const float boxFade = saturate(min(edgeDist.x, min(edgeDist.y, edgeDist.z)) * 7.0f);
    const float camDist = length(posCamRel);
    const float nearM = max(uBoxSizeAndNearFade.w, 0.25f);
    const float nearFade = smoothstep(nearM * 0.55f, nearM * 1.85f, camDist);
    const float farFade = 1.0f - smoothstep(boxSize.x * 0.34f, boxSize.x * 0.49f, camDist);
    const float rateAlpha = hailParticle ? saturate(hailIntensity) : (snowParticle ? saturate(uSnowParams.x) : saturate(uWindAndFall.w));
    const float fade = sheltered ? 0.0f : (boxFade * nearFade * farFade * frontW * lerp(0.55f, 1.0f, rnd.w) * rateAlpha);

    if (fade <= 1e-3f || camDist <= 0.10f)
    {
        o.positionCS = float4(2.0f, 2.0f, 2.0f, 1.0f);
        o.uv = float2(0.0f, 0.0f);
        o.alpha = 0.0f;
        o.isSnow = hailParticle ? 2.0f : (snowParticle ? 1.0f : 0.0f);
        o.snowAtlas = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return o;
    }

    const float3 viewDir = posCamRel / max(camDist, 1e-3f);
    float3 sideVec;
    float3 upVec;
    float halfWidth;
    float streakLen;
    float4 snowAtlasInfo = float4(0.0f, 0.0f, 0.0f, 0.0f);

    if (hailParticle)
    {
        const float3 relVel = dropVel - uCamVelAndShutter.xyz * 0.25f;
        const float velLen = length(relVel);
        upVec = (velLen > 1e-3f) ? (relVel / velLen) : float3(0.0f, 0.0f, -1.0f);
        const float stoneRadius = lerp(0.015f, 0.032f, rnd.w) * (1.0f + camDist * 0.022f);
        halfWidth = stoneRadius;
        streakLen = stoneRadius * lerp(2.8f, 4.2f, rnd.z);
        sideVec = cross(viewDir, upVec);
        const float sideLenSq = dot(sideVec, sideVec);
        sideVec = (sideLenSq > 1e-5f)
            ? (sideVec * rsqrt(sideLenSq))
            : normalize(cross(float3(1.0f, 0.0f, 0.0f), upVec + float3(0.0f, 0.001f, 0.0f)));
    }
    else if (!snowParticle)
    {
        const float3 relVel = dropVel - uCamVelAndShutter.xyz * 0.30f;
        const float velLen = length(relVel);
        upVec = (velLen > 1e-3f) ? (relVel / velLen) : float3(0.0f, 0.0f, -1.0f);
        const float dropSize = clamp(uRainTintAndSize.w, 0.35f, 2.0f);
        streakLen = clamp(velLen * max(uCamVelAndShutter.w, 0.012f), 0.09f, 0.44f) * dropSize;
        halfWidth = (0.0055f + camDist * 0.00065f) * dropSize;
        sideVec = cross(viewDir, upVec);
        const float sideLenSq = dot(sideVec, sideVec);
        sideVec = (sideLenSq > 1e-5f)
            ? (sideVec * rsqrt(sideLenSq))
            : normalize(cross(float3(1.0f, 0.0f, 0.0f), upVec + float3(0.0f, 0.001f, 0.0f)));
    }
    else
    {
        // Camera-facing textured 2x2 snowflake quad with gentle per-flake tumble rotation & near-camera bokeh.
        const float velLen = length(dropVel);
        const float3 velDir = (velLen > 1e-3f) ? (dropVel / velLen) : float3(0.0f, 0.0f, -1.0f);
        float3 baseSide = cross(viewDir, velDir);
        const float sideLenSq = dot(baseSide, baseSide);
        baseSide = (sideLenSq > 1e-5f)
            ? (baseSide * rsqrt(sideLenSq))
            : normalize(cross(float3(0.0f, 0.0f, 1.0f), viewDir + float3(0.001f, 0.0f, 0.0f)));
        const float3 baseUp = normalize(cross(baseSide, viewDir));

        // Weighted 2x2 tile selection: ~22% dendritic crystal, ~24% stellar plate, ~28% clump A, ~26% clump B
        const uint tileHash = wpHashU32(instanceId ^ 0x9E3779B9u);
        const float tileU = float(tileHash & 0xFFFFu) * (1.0f / 65535.0f);
        const uint tileIdx = (tileU < 0.22f) ? 0u : ((tileU < 0.46f) ? 1u : ((tileU < 0.74f) ? 2u : 3u));
        const float2 tileOrigin = float2((tileIdx & 1u) != 0u ? 0.5f : 0.0f, (tileIdx >= 2u) ? 0.5f : 0.0f);
        const float nearBokehBias = (1.0f - smoothstep(0.65f, 2.30f, camDist)) * 2.1f;
        snowAtlasInfo = float4(tileOrigin.x, tileOrigin.y, nearBokehBias, 0.0f);

        // Slow individual tumble rotation in view plane (lightly wind-stretched in heavy blizzards)
        const float blizzardT = saturate((velLen - 1.65f) * 0.55f);
        const float spinSpeed = lerp(-1.25f, 1.25f, rnd.y);
        const float rotAng = rnd.x * 6.2831853f + t * spinSpeed;
        float sR = 0.0f, cR = 1.0f;
        sincos(rotAng, sR, cR);
        sideVec = baseSide * cR + baseUp * sR;
        upVec   = -baseSide * sR + baseUp * cR;

        const float flakeRadius = lerp(0.024f, 0.052f, rnd.w) * (1.0f + camDist * 0.032f);
        halfWidth = flakeRadius;
        const float blizzardStretch = 1.0f + blizzardT * 0.45f;
        streakLen = flakeRadius * 2.0f * blizzardStretch;
    }

    static const float2 kQuadCorners[6] = {
        float2(-1.0f, 0.0f),
        float2( 1.0f, 0.0f),
        float2(-1.0f, 1.0f),
        float2(-1.0f, 1.0f),
        float2( 1.0f, 0.0f),
        float2( 1.0f, 1.0f)
    };
    const float2 corner = kQuadCorners[vertexId % 6u];
    const float3 vPosCamRel = posCamRel +
                              sideVec * (corner.x * halfWidth) +
                              upVec * ((corner.y - 0.5f) * streakLen);

    o.positionCS = mul(uViewProj, float4(vPosCamRel, 1.0f));
    o.uv = float2(corner.x * 0.5f + 0.5f, corner.y);
    o.alpha = fade;
    o.isSnow = hailParticle ? 2.0f : (snowParticle ? 1.0f : 0.0f);
    o.snowAtlas = snowAtlasInfo;
    return o;
}
)") + R"(
float4 PSWeatherPrecip(VSPrecipOut i) : SV_Target0
{
    if (i.alpha <= 1e-3f)
    {
        discard;
    }
    // Software scene depth occlusion against render-res world depth (works identically at full upscaled
    // output resolution after DLSS-RR / DLSS SR / Native TAA without temporal particle erasure!).
    const float2 depthUv = saturate(i.positionCS.xy * uViewportInvAndRevZ.xy);
    const float sceneD = gSceneDepth.SampleLevel(sPointClamp, depthUv, 0.0f);
    if (uViewportInvAndRevZ.z > 0.5f)
    {
        if (i.positionCS.z < sceneD)
        {
            discard;
        }
    }
    else
    {
        if (i.positionCS.z > sceneD)
        {
            discard;
        }
    }
    if (i.isSnow > 1.5f)
    {
        // Hard glossy white-blue hailstone ice pellet impostor (analytic sphere normal + icy glint)
        const float2 p = i.uv * 2.0f - 1.0f;
        const float r2 = dot(p, p);
        if (r2 > 1.0f)
        {
            discard;
        }
        const float nz = sqrt(max(0.0f, 1.0f - r2));
        const float3 n = normalize(float3(p.x, p.y, nz));
        const float ndl = saturate(dot(n, normalize(float3(-0.35f, 0.55f, 0.75f))));
        const float spec = pow(saturate(dot(n, normalize(float3(-0.20f, 0.40f, 0.89f)))), 14.0f);
        const float rim = smoothstep(1.0f, 0.62f, sqrt(r2));
        const float outAlpha = saturate(rim * i.alpha * 0.94f);
        if (outAlpha <= 0.01f)
        {
            discard;
        }
        const float3 iceRgb = max(
            uRainTintAndSize.rgb * (0.95f + 0.95f * ndl) +
            float3(0.22f, 0.26f, 0.34f) * (0.55f + spec * 1.45f), 0.0f);
        return float4(iceRgb, outAlpha);
    }
    if (i.isSnow > 0.5f)
    {
        // Sample 256x256 mipmapped 2x2 snowflake atlas (R8_UNORM, MaxLOD=7 prevents cross-tile bleed!)
        // with near-camera optical bokeh softness via SampleBias.
        const float2 tileLocalUv = clamp(saturate(i.uv), 0.02f, 0.98f);
        const float2 atlasUv = i.snowAtlas.xy + tileLocalUv * 0.5f;
        const float flakeMask = saturate(gSnowAtlas.SampleBias(sLinearClamp, atlasUv, i.snowAtlas.z));
        const float outAlpha = saturate(flakeMask * i.alpha * 0.92f);
        if (outAlpha <= 0.008f)
        {
            discard;
        }
        // Bright cool-white linear snow lit by active EEP sky/sun tint
        const float3 snowRgb = max(uRainTintAndSize.rgb * 1.48f + float3(0.035f, 0.040f, 0.052f), 0.0f);
        return float4(snowRgb, outAlpha);
    }

    const float across = sin(saturate(i.uv.x) * 3.14159265f);
    const float along = pow(saturate(i.uv.y), 0.65f) * pow(saturate(1.0f - i.uv.y), 1.35f) * 3.2f;
    const float shape = pow(max(across, 0.0f), 1.45f) * saturate(along);
    const float outAlpha = saturate(shape * i.alpha * 0.50f);
    if (outAlpha <= 0.004f)
    {
        discard;
    }
    return float4(max(uRainTintAndSize.rgb, 0.0f), outAlpha);
}
)";
        return sNativeWeatherPrecipHlsl.c_str();
    }

    const char* firedodoGetNativeWeatherAtmoFxHlsl() noexcept
    {
        static const std::string sNativeWeatherAtmoFxHlsl = std::string(R"(
cbuffer WeatherAtmoFxCB : register(b0)
{
    row_major float4x4 uViewProj;
    float4 uCamOriginAndTime;    // xyz=camWorldPos, w=weatherTimeSec
    float4 uWindAndRain;         // xy=windXY(m/s), z=rainIntensity(0..1), w=wetness(0..1)
    float4 uTintAndSnow;         // rgb=linear HDR tint, w=snowIntensity(0..1)
    float4 uShelterParams;       // x=shelterSnapX, y=shelterSnapY, z=shelterTopWorldZ, w=shelterRangeZ
    float4 uFrontOriginAndDir;   // xy=frontOriginXY, zw=frontDirXY
    float4 uFrontStateAndWater;  // x=frontPosAlongDir, y=frontHalfWidth, z=flags(b0=shelter,b1=front,b2=splash/drip,b3=spindrift,b4=breath), w=waterHeightZ
    float4 uViewportInvAndRevZ;  // xy=1/targetDims, z=reverseZ(0/1), w=snowCover(0..1)
    float4 uCounts;              // x=splashCount, y=dripCount, z=spindriftCount, w=breathPuffCount
    float4 uSpindriftDrift;      // xy=accumulated spindrift drift (m, 2080m periodic), zw=diamond-dust drift (m, 2000m periodic)
    float4 uThermalFxParams;     // x=temperatureC, y=heatSteamInt(0..1), z=diamondDustInt(0..1), w=thermalParticleCount
    float4 uBreathPosAndRate[8]; // xyz=mouthWorldPos, w=breathRateHz (0=off)
    float4 uBreathDirAndPhase[8];// xyz=unitHeadFwd, w=accumulatedCyclePhase01
};

Texture2D<float> gShelterDepth : register(t0);
Texture2D<float> gSceneDepth   : register(t1);
SamplerState     sPointClamp   : register(s0);

struct VSAtmoOut
{
    float4 positionCS : SV_Position;
    float2 uv         : TEXCOORD0;
    float4 params     : TEXCOORD1; // x=alpha, y=mode(0=crownSplash,1=softMistSpindrift,2=eaveDrip,3=breathVapor), z=age01, w=seed01
};

uint waHashU32(uint x)
{
    x ^= x >> 16u;
    x *= 0x7feb352du;
    x ^= x >> 15u;
    x *= 0x846ca68bu;
    x ^= x >> 16u;
    return x;
}

float4 waHash4(uint id)
{
    const uint h0 = waHashU32(id * 4u + 0u);
    const uint h1 = waHashU32(id * 4u + 1u);
    const uint h2 = waHashU32(id * 4u + 2u);
    const uint h3 = waHashU32(id * 4u + 3u);
    return float4(
        float(h0 & 0x00FFFFFFu) * (1.0f / 16777216.0f),
        float(h1 & 0x00FFFFFFu) * (1.0f / 16777216.0f),
        float(h2 & 0x00FFFFFFu) * (1.0f / 16777216.0f),
        float(h3 & 0x00FFFFFFu) * (1.0f / 16777216.0f));
}

float waHashCell2D(int2 c)
{
    const uint h = waHashU32(uint(c.x) * 374761393u + waHashU32(uint(c.y) * 668265263u + 0x9e3779b9u));
    return float(h & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

float waNoise2D(float2 p)
{
    const int2 i = int2(floor(p));
    const float2 f = frac(p);
    const float2 u = f * f * (3.0f - 2.0f * f);
    const float h00 = waHashCell2D(i);
    const float h10 = waHashCell2D(i + int2(1, 0));
    const float h01 = waHashCell2D(i + int2(0, 1));
    const float h11 = waHashCell2D(i + int2(1, 1));
    return lerp(lerp(h00, h10, u.x), lerp(h01, h11, u.x), u.y);
}

float waEvalCoastalFrontWeight(float2 worldXY)
{
    const uint flags = uint(uFrontStateAndWater.z + 0.5f);
    if ((flags & 2u) == 0u)
    {
        return 1.0f;
    }
    const float2 d = worldXY - uFrontOriginAndDir.xy;
    const float proj = dot(d, uFrontOriginAndDir.zw);
    const float warp = (waNoise2D(worldXY * 0.008f) - 0.5f) * 60.0f;
    const float distFromCenter = abs(proj - uFrontStateAndWater.x + warp);
    const float halfW = max(uFrontStateAndWater.y, 12.0f);
    const float edgeSoft = max(halfW * 0.85f, 28.0f);
    return 1.0f - smoothstep(max(halfW - edgeSoft, 0.0f), halfW + edgeSoft, distFromCenter);
}

float2 waWorldToShelterUv(float2 worldXY)
{
    return float2(
        (worldXY.x - uShelterParams.x) * (1.0f / 64.0f) + 0.5f,
        0.5f - (worldXY.y - uShelterParams.y) * (1.0f / 64.0f));
}

bool waSampleShelterHeight(float2 worldXY, out float outSurfaceZ)
{
    outSurfaceZ = uFrontStateAndWater.w;
    const uint flags = uint(uFrontStateAndWater.z + 0.5f);
    if ((flags & 1u) == 0u || uShelterParams.w <= 1.0f)
    {
        return false;
    }
    const float2 uv = waWorldToShelterUv(worldXY);
    if (uv.x <= 0.008f || uv.x >= 0.992f || uv.y <= 0.008f || uv.y >= 0.992f)
    {
        return false;
    }
    const float sd = gShelterDepth.SampleLevel(sPointClamp, uv, 0.0f);
    if (sd >= 0.9995f)
    {
        return false;
    }
    outSurfaceZ = uShelterParams.z - sd * uShelterParams.w;
    return true;
}

VSAtmoOut waMakeDead()
{
    VSAtmoOut o;
    o.positionCS = float4(2.0f, 2.0f, 2.0f, 1.0f);
    o.uv = float2(0.0f, 0.0f);
    o.params = float4(0.0f, 0.0f, 0.0f, 0.0f);
    return o;
}
)") + std::string(R"(
VSAtmoOut VSWeatherAtmoFx(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
{
    const uint splashCount    = uint(max(uCounts.x, 0.0f) + 0.5f);
    const uint dripCount      = uint(max(uCounts.y, 0.0f) + 0.5f);
    const uint spindriftCount = uint(max(uCounts.z, 0.0f) + 0.5f);
    const uint breathCount    = uint(max(uCounts.w, 0.0f) + 0.5f);
    const uint thermalCount   = uint(max(uThermalFxParams.w, 0.0f) + 0.5f);
    const uint dripEnd        = splashCount + dripCount;
    const uint spindriftEnd   = dripEnd + spindriftCount;
    const uint breathEnd      = spindriftEnd + breathCount;
    const uint totalEnd       = breathEnd + thermalCount;
    if (instanceId >= totalEnd)
    {
        return waMakeDead();
    }

    const uint flags = uint(uFrontStateAndWater.z + 0.5f);
    const float t = uCamOriginAndTime.w;
    const float waterZ = uFrontStateAndWater.w;

    float3 centerWorld = float3(0.0f, 0.0f, 0.0f);
    float3 sideVec = float3(1.0f, 0.0f, 0.0f);
    float3 upVec = float3(0.0f, 0.0f, 1.0f);
    float halfW = 0.0f;
    float halfH = 0.0f;
    float alpha = 0.0f;
    float mode = 0.0f;
    float age01 = 0.0f;
    float seed01 = 0.0f;

    if (instanceId < splashCount)
    {
        // B2: Rain impact crown splashes + heavy-rain hovering impact mist on roofs, roads, ground & water
        const float4 rnd = waHash4(instanceId + 17u);
        const float cycleDur = lerp(0.22f, 0.38f, rnd.w);
        const float phaseT = t / cycleDur + rnd.x;
        const uint cycleIdx = uint(floor(max(phaseT, 0.0f)));
        const float cycleFrac = frac(phaseT);
        if (cycleFrac > 0.62f)
        {
            return waMakeDead();
        }
        age01 = cycleFrac / 0.62f;

        const float4 posRnd = waHash4(instanceId ^ (cycleIdx * 2654435761u));
        const float2 snapCamXY = floor(uCamOriginAndTime.xy * 0.5f) * 2.0f;
        const float2 worldXY = snapCamXY + (posRnd.xy - 0.5f) * 22.0f;

        float surfaceZ = waterZ;
        const bool hasSurface = waSampleShelterHeight(worldXY, surfaceZ);
        if (!hasSurface && abs(waterZ - uCamOriginAndTime.z) > 16.0f)
        {
            return waMakeDead();
        }
        const float hitZ = hasSurface ? max(surfaceZ, waterZ) : waterZ;
        const float dzCam = abs(hitZ - uCamOriginAndTime.z);
        if (dzCam > 18.0f)
        {
            return waMakeDead();
        }
        const float frontW = waEvalCoastalFrontWeight(worldXY);
        const float distXY = length(worldXY - uCamOriginAndTime.xy);
        const float distFade = smoothstep(0.9f, 2.2f, distXY) * (1.0f - smoothstep(14.0f, 21.0f, distXY)) *
            (1.0f - smoothstep(11.0f, 18.0f, dzCam));
        if (distFade * frontW <= 0.01f)
        {
            return waMakeDead();
        }

        const bool isMist = (posRnd.z > 0.60f) && (uWindAndRain.z > 0.42f);
        seed01 = posRnd.w;
        if (!isMist)
        {
            mode = 0.0f;
            halfW = lerp(0.045f, 0.105f, posRnd.w) * lerp(0.50f, 1.15f, age01);
            halfH = lerp(0.035f, 0.085f, posRnd.z) * (0.35f + 0.75f * sin(age01 * 3.14159265f));
            centerWorld = float3(worldXY, hitZ + halfH + 0.015f);
            alpha = sin(age01 * 3.14159265f) * saturate(uWindAndRain.z * 1.15f) * distFade * frontW * 0.34f;
        }
        else
        {
            mode = 1.0f;
            halfW = lerp(0.24f, 0.50f, posRnd.w) * lerp(0.75f, 1.35f, age01);
            halfH = lerp(0.09f, 0.20f, posRnd.z);
            centerWorld = float3(worldXY, hitZ + halfH + 0.04f + age01 * 0.06f);
            alpha = sin(age01 * 3.14159265f) * smoothstep(0.42f, 0.95f, uWindAndRain.z) * distFade * frontW * 0.14f;
        }

        const float3 posRel = centerWorld - uCamOriginAndTime.xyz;
        const float3 viewDir = normalize(posRel + float3(0.0f, 0.0f, 1e-5f));
        upVec = float3(0.0f, 0.0f, 1.0f);
        float3 s = cross(viewDir, upVec);
        const float sLenSq = dot(s, s);
        sideVec = (sLenSq > 1e-5f) ? (s * rsqrt(sLenSq)) : float3(1.0f, 0.0f, 0.0f);
    }
    else if (instanceId < dripEnd)
    {
        // B3: Roof eave drips detected from sharp height drops in gShelterDepth (world-locked meter grid!)
        if ((flags & 1u) == 0u || uShelterParams.w <= 1.0f)
        {
            return waMakeDead();
        }
        const uint localId = instanceId - splashCount;
        const int gx = int(localId % 21u) - 10;
        const int gy = int(localId / 21u) - 10;
        const int2 worldCell = int2(floor(uCamOriginAndTime.xy)) + int2(gx, gy);
        const uint cellHash = waHashU32(uint(worldCell.x * 73856093) ^ uint(worldCell.y * 19349663) ^ 0x51F3A12Du);
        const float4 cRnd = waHash4(cellHash);
        const float2 candXY = float2(worldCell) + 0.5f + (cRnd.xy - 0.5f) * 0.65f;

        const float2 sUv = waWorldToShelterUv(candXY);
        if (sUv.x <= 0.015f || sUv.x >= 0.985f || sUv.y <= 0.015f || sUv.y >= 0.985f)
        {
            return waMakeDead();
        }
        const float dC = gShelterDepth.SampleLevel(sPointClamp, sUv, 0.0f);
        if (dC >= 0.9990f)
        {
            return waMakeDead();
        }
        const float zC = uShelterParams.z - dC * uShelterParams.w;
        if (zC <= waterZ + 0.75f || abs(zC - uCamOriginAndTime.z) > 14.0f)
        {
            return waMakeDead();
        }

        // Probe 4 neighbors at +-3 texels (+-0.375m); note Shelter V decreases as world Y increases!
        const float du = 3.0f / 512.0f;
        const float dPx = gShelterDepth.SampleLevel(sPointClamp, sUv + float2( du, 0.0f), 0.0f);
        const float dNx = gShelterDepth.SampleLevel(sPointClamp, sUv + float2(-du, 0.0f), 0.0f);
        const float dPy = gShelterDepth.SampleLevel(sPointClamp, sUv + float2(0.0f, -du), 0.0f);
        const float dNy = gShelterDepth.SampleLevel(sPointClamp, sUv + float2(0.0f,  du), 0.0f);

        float maxD = dPx;
        float2 edgeDir = float2(1.0f, 0.0f);
        if (dNx > maxD) { maxD = dNx; edgeDir = float2(-1.0f, 0.0f); }
        if (dPy > maxD) { maxD = dPy; edgeDir = float2(0.0f, 1.0f); }
        if (dNy > maxD) { maxD = dNy; edgeDir = float2(0.0f, -1.0f); }

        const float zMinN = (maxD >= 0.9990f) ? waterZ : max(uShelterParams.z - maxD * uShelterParams.w, waterZ);
        const float dropH = zC - zMinN;
        if (dropH < 1.35f)
        {
            return waMakeDead();
        }

        const float dripAct = max(uWindAndRain.z, smoothstep(0.32f, 0.85f, uWindAndRain.w) * 0.65f);
        if (dripAct <= 0.02f)
        {
            return waMakeDead();
        }
        const float period = lerp(1.90f, 0.55f, saturate(dripAct)) * lerp(0.72f, 1.38f, cRnd.z);
        const float tCycle = frac(t / period + cRnd.w) * period;
        const float fallLimit = clamp(dropH - 0.08f, 0.8f, 8.5f);
        const float hangDur = 0.16f;
        float dropZ = zC - 0.04f;
        float fallSpeed = 0.0f;
        float2 driftXY = float2(0.0f, 0.0f);
        if (tCycle > hangDur)
        {
            const float tFall = tCycle - hangDur;
            const float distF = 0.5f * 8.2f * tFall * tFall;
            if (distF > fallLimit)
            {
                return waMakeDead();
            }
            dropZ = zC - 0.04f - distF;
            fallSpeed = 8.2f * tFall;
            driftXY = clamp(uWindAndRain.xy, -14.0f, 14.0f) * (0.045f * tFall);
            age01 = saturate(distF / max(fallLimit, 0.5f));
        }
        else
        {
            age01 = 0.0f;
        }

        const float2 eaveXY = candXY + edgeDir * 0.22f + driftXY;
        const float frontW = waEvalCoastalFrontWeight(eaveXY);
        const float distXY = length(eaveXY - uCamOriginAndTime.xy);
        const float distFade = smoothstep(0.5f, 1.4f, distXY) * (1.0f - smoothstep(10.5f, 15.0f, distXY));
        if (distFade * frontW <= 0.01f)
        {
            return waMakeDead();
        }

        mode = 2.0f;
        seed01 = cRnd.w;
        centerWorld = float3(eaveXY, dropZ);
        halfW = lerp(0.011f, 0.008f, saturate(fallSpeed * 0.15f));
        halfH = clamp(0.016f + fallSpeed * 0.022f, 0.016f, 0.165f);
        alpha = (tCycle <= hangDur ? smoothstep(0.0f, hangDur, tCycle) : (1.0f - age01 * 0.35f)) *
            saturate(dripAct * 1.25f) * distFade * frontW * 0.72f;

        const float3 posRel = centerWorld - uCamOriginAndTime.xyz;
        const float3 viewDir = normalize(posRel + float3(0.0f, 0.0f, 1e-5f));
        upVec = float3(0.0f, 0.0f, 1.0f);
        float3 s = cross(viewDir, upVec);
        const float sLenSq = dot(s, s);
        sideVec = (sLenSq > 1e-5f) ? (s * rsqrt(sLenSq)) : float3(1.0f, 0.0f, 0.0f);
    }
)") + std::string(R"(
    else if (instanceId < spindriftEnd)
    {
        // B4: Blizzard ground-skimming wind-swept snow spindrift ribbons
        // Use CPU-integrated monotonic drift vector with discrete {0.75, 1.0, 1.25} speed tiers
        // (all exact integer multiples of boxXY=26m at the 2080m wrap period) so wind shifts never jump!
        const uint localId = instanceId - dripEnd;
        const float4 rnd = waHash4(localId + 7919u);
        const float windSpd = length(uWindAndRain.xy);
        const float2 windDir = (windSpd > 0.1f) ? (uWindAndRain.xy / windSpd) : float2(1.0f, 0.0f);
        const float speedMul = 0.75f + 0.25f * min(floor(rnd.w * 3.0f), 2.0f);
        const float boxXY = 26.0f;
        const float2 advXY = rnd.xy * boxXY + uSpindriftDrift.xy * speedMul;
        const float2 relXY = (frac((advXY - uCamOriginAndTime.xy) / boxXY + 0.5f) - 0.5f) * boxXY;
        const float2 worldXY = uCamOriginAndTime.xy + relXY;

        float groundZ = waterZ;
        const bool hasGround = waSampleShelterHeight(worldXY, groundZ);
        if (!hasGround || groundZ <= waterZ + 0.10f || abs(groundZ - uCamOriginAndTime.z) > 12.0f)
        {
            return waMakeDead();
        }
        const float frontW = waEvalCoastalFrontWeight(worldXY);
        const float distXY = length(relXY);
        const float distFade = smoothstep(1.2f, 3.2f, distXY) * (1.0f - smoothstep(9.0f, 12.8f, distXY)) *
            (1.0f - smoothstep(7.5f, 12.0f, abs(groundZ - uCamOriginAndTime.z)));
        const float blizzardStr = max(
            smoothstep(0.35f, 0.90f, uTintAndSnow.w) * smoothstep(2.5f, 8.0f, windSpd),
            smoothstep(0.40f, 0.85f, uViewportInvAndRevZ.w) * smoothstep(5.0f, 11.0f, windSpd));
        if (distFade * frontW * blizzardStr <= 0.01f)
        {
            return waMakeDead();
        }

        const float bob = sin(t * lerp(1.2f, 2.4f, rnd.z) + rnd.x * 6.283185f) * 0.10f;
        const float hAbove = lerp(0.20f, 0.85f, rnd.z) + bob;
        centerWorld = float3(worldXY, groundZ + hAbove);
        halfW = lerp(0.85f, 1.75f, rnd.w);
        halfH = lerp(0.18f, 0.38f, rnd.z);
        mode = 1.0f;
        age01 = frac(t * 0.25f + rnd.y);
        seed01 = rnd.x;
        alpha = blizzardStr * distFade * frontW * lerp(0.11f, 0.22f, rnd.w);

        const float3 posRel = centerWorld - uCamOriginAndTime.xyz;
        const float3 viewDir = normalize(posRel + float3(0.0f, 0.0f, 1e-5f));
        const float3 windVec3 = float3(windDir.x, windDir.y, 0.0f);
        float3 camRight = cross(viewDir, float3(0.0f, 0.0f, 1.0f));
        const float crLenSq = dot(camRight, camRight);
        camRight = (crLenSq > 1e-5f) ? (camRight * rsqrt(crLenSq)) : float3(1.0f, 0.0f, 0.0f);
        // Align ribbon along wind while avoiding paper-thin edge-on collapse
        const float edgeAlignment = abs(dot(windVec3, viewDir));
        sideVec = normalize(lerp(windVec3, camRight, saturate(edgeAlignment * 0.65f)));
        upVec = normalize(cross(sideVec, viewDir));
    }
    else if (instanceId < breathEnd)
    {
        // B5: Cold breath condensation vapor puffs from nearest outdoor avatars' mouths
        const uint localId = instanceId - spindriftEnd;
        const uint avIdx = localId / 6u;
        const uint puffIdx = localId % 6u;
        if (avIdx >= 8u)
        {
            return waMakeDead();
        }
        const float4 mpr = uBreathPosAndRate[avIdx];
        const float4 fdp = uBreathDirAndPhase[avIdx];
        const float rateHz = mpr.w;
        if (rateHz <= 0.05f || mpr.z <= waterZ + 0.12f)
        {
            return waMakeDead();
        }
        // Warm indoors -> suppress cold breath vapor cleanly when avatar is under a roof
        float roofZ = waterZ;
        if (waSampleShelterHeight(mpr.xy, roofZ) && mpr.z < roofZ - 0.30f)
        {
            return waMakeDead();
        }

        // Use CPU-integrated monotonic breath cycle phase (fdp.w in [0,1)) so avatar speed/cadence
        // changes accelerate smoothly without jumping mid-exhale!
        const float effRateHz = clamp(rateHz, 0.20f, 0.60f);
        const float period = 1.0f / effRateHz;
        const float puffDelayCycles = float(puffIdx) * 0.060f * effRateHz;
        const float cycleT = frac(fdp.w - puffDelayCycles + 1.0f) * period;
        const float lifeSec = 1.35f;
        if (cycleT > lifeSec)
        {
            return waMakeDead();
        }
        age01 = cycleT / lifeSec;

        const float4 pRnd = waHash4(avIdx * 31u + puffIdx * 7u + 131u);
        const float3 fwd = normalize(fdp.xyz + float3(1e-5f, 0.0f, 0.0f));
        const float3 sideJitter = normalize(cross(fwd, float3(0.0f, 0.0f, 1.0f)) + float3(0.0f, 1e-4f, 0.0f));
        const float jetDist = 0.03f + 0.26f * (1.0f - exp(-age01 * 2.7f));
        const float riseZ = 0.07f * age01 + 0.22f * age01 * age01;
        const float2 windDrift = clamp(uWindAndRain.xy, -10.0f, 10.0f) * (0.045f * age01);
        const float wobble = sin(t * 2.8f + pRnd.x * 6.283185f) * 0.025f * age01;

        centerWorld = mpr.xyz + fwd * jetDist +
            sideJitter * ((pRnd.y - 0.5f) * 0.035f + wobble) +
            float3(windDrift.x, windDrift.y, riseZ);

        const float3 posRel = centerWorld - uCamOriginAndTime.xyz;
        const float camDist = length(posRel);
        const float tempColdStr = 1.0f - smoothstep(-10.0f, 5.5f, uThermalFxParams.x);
        const float coldStr = saturate(max(tempColdStr, max(uTintAndSnow.w * 1.15f, uViewportInvAndRevZ.w * 1.10f)));
        const float distFade = smoothstep(0.32f, 0.72f, camDist) * (1.0f - smoothstep(14.0f, 21.0f, camDist));
        const float lifeEnv = smoothstep(0.0f, 0.16f, age01) * pow(max(1.0f - age01, 0.0f), 1.35f);
        if (coldStr * distFade * lifeEnv <= 0.008f)
        {
            return waMakeDead();
        }

        const float puffR = lerp(0.032f, 0.160f, pow(age01, 0.75f)) * lerp(0.85f, 1.18f, pRnd.z);
        halfW = puffR;
        halfH = puffR * lerp(0.90f, 1.15f, pRnd.w);
        mode = 3.0f;
        seed01 = pRnd.x;
        alpha = lifeEnv * coldStr * distFade * 0.19f;

        const float3 viewDir = posRel / max(camDist, 1e-3f);
        float3 baseSide = cross(viewDir, float3(0.0f, 0.0f, 1.0f));
        const float bsLenSq = dot(baseSide, baseSide);
        baseSide = (bsLenSq > 1e-5f) ? (baseSide * rsqrt(bsLenSq)) : float3(1.0f, 0.0f, 0.0f);
        const float3 baseUp = normalize(cross(baseSide, viewDir));
        const float spinA = (pRnd.w - 0.5f) * 6.283185f + age01 * lerp(-1.2f, 1.2f, pRnd.y);
        float sA = 0.0f, cA = 1.0f;
        sincos(spinA, sA, cA);
        sideVec = baseSide * cA + baseUp * sA;
        upVec = -baseSide * sA + baseUp * cA;
    }
    else
    {
        // Phase 6 Thermal Particles: Mode 4 = Post-rain Heat Steam wisps (>22 C), Mode 5 = Sunlit Diamond Dust (<-9 C)
        const uint localId = instanceId - breathEnd;
        const float4 rnd = waHash4(localId * 17u + 503u);
        const float steamInt = saturate(uThermalFxParams.y);
        const float dustInt = saturate(uThermalFxParams.z);
        if (steamInt > 0.02f)
        {
            const float boxXY = 26.0f;
            const float2 cellXY = floor(uCamOriginAndTime.xy / boxXY) * boxXY;
            float2 worldXY = cellXY + (rnd.xy - 0.5f) * boxXY;
            worldXY += round((uCamOriginAndTime.xy - worldXY) / boxXY) * boxXY;

            float surfZ = waterZ;
            if (!waSampleShelterHeight(worldXY, surfZ) || surfZ <= waterZ + 0.05f)
            {
                return waMakeDead();
            }
            const float lifeSec = lerp(3.4f, 6.2f, rnd.z);
            age01 = frac(t / lifeSec + rnd.w);
            const float2 driftXY = clamp(uWindAndRain.xy, -8.0f, 8.0f) * (0.28f * age01 * lifeSec);
            const float riseZ = 0.14f + age01 * lerp(0.95f, 1.85f, rnd.z);
            centerWorld = float3(worldXY.x + driftXY.x, worldXY.y + driftXY.y, surfZ + riseZ);

            const float3 posRel = centerWorld - uCamOriginAndTime.xyz;
            const float camDist = length(posRel);
            const float distFade = smoothstep(1.2f, 3.6f, camDist) * (1.0f - smoothstep(15.0f, 24.0f, camDist));
            const float lifeEnv = smoothstep(0.0f, 0.22f, age01) * (1.0f - smoothstep(0.55f, 1.0f, age01));
            const float frontW = waEvalCoastalFrontWeight(worldXY);
            alpha = steamInt * distFade * lifeEnv * frontW * 0.14f;
            halfW = lerp(0.55f, 1.45f, age01) * lerp(0.75f, 1.35f, rnd.w);
            halfH = lerp(0.45f, 1.25f, age01) * lerp(0.80f, 1.25f, rnd.z);
            mode = 4.0f;
            seed01 = rnd.x;

            const float3 viewDir = posRel / max(camDist, 1e-3f);
            float3 baseSide = cross(viewDir, float3(0.0f, 0.0f, 1.0f));
            const float bsLenSq = dot(baseSide, baseSide);
            baseSide = (bsLenSq > 1e-5f) ? (baseSide * rsqrt(bsLenSq)) : float3(1.0f, 0.0f, 0.0f);
            sideVec = baseSide;
            upVec = normalize(cross(baseSide, viewDir));
        }
        else if (dustInt > 0.02f)
        {
            const float boxXY = 20.0f;
            const float boxZ = 10.0f;
            // Fynd 25: Use CPU-integrated monotonic diamond-dust drift (uSpindriftDrift.zw, 2000m = 100 * 20m)
            // so wind shifts never cause particles to teleport/jump over long sessions!
            const float2 driftXY = uSpindriftDrift.zw;
            const float2 advXY = rnd.xy * boxXY + driftXY;
            float2 worldXY = uCamOriginAndTime.xy + (frac((advXY - uCamOriginAndTime.xy) / boxXY + 0.5f) - 0.5f) * boxXY;
            float worldZ = uCamOriginAndTime.z + frac(rnd.z - t * 0.018f + sin(t * 0.6f + rnd.w * 6.283f) * 0.03f) * boxZ - boxZ * 0.42f;
            if (worldZ <= waterZ + 0.15f)
            {
                return waMakeDead();
            }
            float roofZ = waterZ;
            if (waSampleShelterHeight(worldXY, roofZ) && worldZ < roofZ - 0.30f)
            {
                return waMakeDead();
            }
            centerWorld = float3(worldXY.x, worldXY.y, worldZ);
            const float3 posRel = centerWorld - uCamOriginAndTime.xyz;
            const float camDist = length(posRel);
            const float distFade = smoothstep(0.8f, 2.2f, camDist) * (1.0f - smoothstep(10.0f, 17.5f, camDist));
            const float twinkle = pow(saturate(sin(t * lerp(3.5f, 7.5f, rnd.w) + rnd.x * 62.83f) * 0.5f + 0.5f), 5.0f);
            alpha = dustInt * distFade * twinkle * 0.85f;
            halfW = lerp(0.011f, 0.024f, rnd.w);
            halfH = halfW;
            mode = 5.0f;
            age01 = twinkle;
            seed01 = rnd.y;

            const float3 viewDir = posRel / max(camDist, 1e-3f);
            float3 baseSide = cross(viewDir, float3(0.0f, 0.0f, 1.0f));
            const float bsLenSq = dot(baseSide, baseSide);
            baseSide = (bsLenSq > 1e-5f) ? (baseSide * rsqrt(bsLenSq)) : float3(1.0f, 0.0f, 0.0f);
            sideVec = baseSide;
            upVec = normalize(cross(baseSide, viewDir));
        }
        else
        {
            return waMakeDead();
        }
    }

    if (alpha <= 1e-3f || halfW <= 1e-4f || halfH <= 1e-4f)
    {
        return waMakeDead();
    }

    static const float2 kQuadCorners[6] = {
        float2(-1.0f, -1.0f),
        float2( 1.0f, -1.0f),
        float2(-1.0f,  1.0f),
        float2(-1.0f,  1.0f),
        float2( 1.0f, -1.0f),
        float2( 1.0f,  1.0f)
    };
    const float2 corner = kQuadCorners[vertexId % 6u];
    const float3 posCamRel = (centerWorld - uCamOriginAndTime.xyz) +
                             sideVec * (corner.x * halfW) +
                             upVec * (corner.y * halfH);

    VSAtmoOut o;
    o.positionCS = mul(uViewProj, float4(posCamRel, 1.0f));
    o.uv = corner * 0.5f + 0.5f;
    o.params = float4(alpha, mode, age01, seed01);
    return o;
}
)") + std::string(R"(
float4 PSWeatherAtmoFx(VSAtmoOut i) : SV_Target0
{
    if (i.params.x <= 1e-3f)
    {
        discard;
    }

    const float2 depthUv = saturate(i.positionCS.xy * uViewportInvAndRevZ.xy);
    const float sceneD = gSceneDepth.SampleLevel(sPointClamp, depthUv, 0.0f);
    const float depthMargin = (uViewportInvAndRevZ.z > 0.5f)
        ? (i.positionCS.z - sceneD)
        : (sceneD - i.positionCS.z);
    if (depthMargin < 0.0f)
    {
        discard;
    }

    const float mode = i.params.y;
    const float age01 = i.params.z;
    const float seed01 = i.params.w;
    const float2 p = i.uv * 2.0f - 1.0f;

    if (mode < 0.5f)
    {
        // Mode 0: B2 Organic Rain Impact Splash (soft fan spray + jittered slender micro-droplets, zero paw-print dots)
        const float fanY = saturate((p.y + 0.95f) * 0.52f);
        const float fanW = lerp(0.28f, 0.92f, fanY * (0.45f + 0.55f * age01));
        const float fanDist = abs(p.x) / max(fanW, 0.15f);
        const float sprayNoise = waNoise2D(float2(p.x * 5.2f + seed01 * 23.1f, p.y * 2.8f - age01 * 3.2f));
        const float fanMist = smoothstep(1.05f, 0.15f, fanDist) *
            smoothstep(0.0f, 0.25f, fanY) * (1.0f - smoothstep(0.35f, 0.98f, fanY)) *
            lerp(0.35f, 1.0f, sprayNoise) * (1.0f - age01 * 0.55f);
        float fineDrops = 0.0f;
        [unroll]
        for (int b = 0; b < 4; ++b)
        {
            const float j0 = frac(sin(float(b) * 19.7f + seed01 * 91.3f) * 43758.5453f);
            const float j1 = frac(sin(float(b) * 41.3f + seed01 * 57.1f) * 43758.5453f);
            const float bx = ((float(b) - 1.5f) * 0.36f + (j0 - 0.5f) * 0.26f) * lerp(0.32f, 0.96f, age01);
            const float by = -0.88f + (0.65f + 0.65f * j1) * sin(age01 * 3.14159265f);
            const float d = length((p - float2(bx, by)) * float2(1.55f, 0.72f));
            fineDrops = max(fineDrops, smoothstep(0.16f, 0.02f, d) * (0.45f + 0.55f * j1));
        }
        const float mask = saturate(max(fanMist * 0.78f, fineDrops * 0.85f));
        const float outA = saturate(mask * i.params.x);
        if (outA <= 0.005f) discard;
        const float3 col = max(uTintAndSnow.rgb * 1.18f + float3(0.020f, 0.024f, 0.032f), 0.0f);
        return float4(col, outA);
    }
    else if (mode < 1.5f)
    {
        // Mode 1: B4 Blizzard Ground Spindrift & B2 Heavy-Rain Impact Mist (soft wind-stretched wispy fbm)
        const float softD = saturate(depthMargin * 2400.0f);
        const float rad = length(float2(p.x, p.y * 1.15f));
        const float env = smoothstep(1.0f, 0.12f, rad);
        const float2 nUv = float2(i.uv.x * 2.8f + seed01 * 17.3f - age01 * 1.4f, i.uv.y * 4.6f + seed01 * 9.1f);
        const float wisp = 0.62f * waNoise2D(nUv) + 0.38f * waNoise2D(nUv * 2.25f + float2(3.7f, -2.1f));
        const float mask = env * smoothstep(0.24f, 0.84f, wisp);
        const float outA = saturate(mask * i.params.x * softD);
        if (outA <= 0.004f) discard;
        const float3 col = max(uTintAndSnow.rgb * 1.36f + float3(0.038f, 0.042f, 0.052f), 0.0f);
        return float4(col, outA);
    }
    else if (mode < 2.5f)
    {
        // Mode 2: B3 Roof Eave Drip (glistening tapered water droplet with bright sky-reflected core)
        const float taper = lerp(0.55f, 1.15f, saturate(1.0f - i.uv.y));
        const float d = length(float2(p.x / max(taper, 0.35f), p.y));
        const float dropBody = smoothstep(0.95f, 0.18f, d);
        const float glint = smoothstep(0.45f, 0.05f, length(p - float2(-0.12f, -0.22f)));
        const float outA = saturate(dropBody * i.params.x);
        if (outA <= 0.005f) discard;
        const float3 col = max(uTintAndSnow.rgb * (1.35f + glint * 1.15f) + float3(0.045f, 0.052f, 0.065f), 0.0f);
        return float4(col, outA);
    }
    else if (mode < 3.5f)
    {
        // Mode 3: B5 Cold Breath Condensation Vapor (soft organic multi-lobe rising plume)
        const float softD = saturate(depthMargin * 2800.0f);
        const float rad = length(p);
        const float env = smoothstep(1.0f, 0.08f, rad);
        const float2 bUv = i.uv * 3.1f + float2(seed01 * 13.7f, age01 * 1.6f);
        const float cloud = 0.65f * waNoise2D(bUv) + 0.35f * waNoise2D(bUv * 2.15f + float2(-4.2f, 6.1f));
        const float mask = env * env * lerp(0.55f, 1.15f, cloud);
        const float outA = saturate(mask * i.params.x * softD);
        if (outA <= 0.004f) discard;
        const float3 col = max(uTintAndSnow.rgb * 1.24f + float3(0.042f, 0.045f, 0.052f), 0.0f);
        return float4(col, outA);
    }
    else if (mode < 4.5f)
    {
        // Mode 4: Phase 6 Post-Rain Ground Heat Steam (slow curling translucent vapor)
        const float softD = saturate(depthMargin * 2200.0f);
        const float rad = length(float2(p.x, p.y * 1.10f));
        const float env = smoothstep(1.0f, 0.08f, rad);
        const float2 sUv = i.uv * 2.6f + float2(seed01 * 19.3f, -age01 * 2.1f);
        const float wisp = 0.60f * waNoise2D(sUv) + 0.40f * waNoise2D(sUv * 2.1f + float2(5.1f, -3.7f));
        const float mask = env * env * smoothstep(0.22f, 0.85f, wisp);
        const float outA = saturate(mask * i.params.x * softD);
        if (outA <= 0.003f) discard;
        const float3 col = max(uTintAndSnow.rgb * float3(1.18f, 1.14f, 1.06f) + float3(0.036f, 0.034f, 0.030f), 0.0f);
        return float4(col, outA);
    }
    else
    {
        // Mode 5: Phase 6 Cold Sunlit Diamond Dust (pinpoint twinkling micro-ice glint)
        const float rad = length(p);
        const float core = smoothstep(0.75f, 0.05f, rad);
        const float crossGlint = smoothstep(0.22f, 0.0f, abs(p.x)) * smoothstep(1.0f, 0.1f, abs(p.y)) +
                                 smoothstep(0.22f, 0.0f, abs(p.y)) * smoothstep(1.0f, 0.1f, abs(p.x));
        const float mask = saturate(core + crossGlint * 0.45f);
        const float outA = saturate(mask * i.params.x);
        if (outA <= 0.008f) discard;
        const float3 col = max(uTintAndSnow.rgb * 2.2f + float3(0.45f, 0.62f, 0.92f), 0.0f);
        return float4(col, outA);
    }
}
)");
        return sNativeWeatherAtmoFxHlsl.c_str();
    }

    const char* firedodoGetNativeIndoorDustHlsl() noexcept
    {
        static const std::string sNativeIndoorDustHlsl = std::string(R"(
cbuffer IndoorDustCB : register(b0)
{
    row_major float4x4 uViewProj;
    float4 uCamOriginAndTime;    // xyz=camWorldPos, w=elapsedTimeSec
    float4 uSunDirAndVis;        // xyz=unitSunDir, w=sunVis(0..1)
    float4 uShelterParams;       // xyz=shelterAnchor(x,y,z+96), w=shelterRangeZ(192)
    float4 uViewportAndFlags;    // xy=1/targetDims, z=reverseZ(0/1), w=flags(b0=shelter,b1=airLight,b2=froxelValid)
    float4 uDustParams;          // x=strength(0..2), y=moteCount, z=froxelNear(0.25), w=froxelFar(128.0)
    float4 uAirLightRow[3];      // clip x, y, w rows for airLight3D
};

Texture2D<float>  gShelterDepth   : register(t0);
Texture2D<float>  gSceneDepth     : register(t1);
Texture3D<float4> gVolFogFroxel3D : register(t2);
Texture3D<float4> gAirLight3D     : register(t3);
SamplerState      sPointClamp     : register(s0);
SamplerState      sLinearClamp    : register(s1);

struct VSIndoorDustOut
{
    float4 positionCS    : SV_Position;
    float2 uv            : TEXCOORD0;
    float4 colorAndAlpha : TEXCOORD1; // rgb=HDR dust scatter color, a=alpha
    float4 fxParams      : TEXCOORD2; // x=diffractAmt(0..1), y=spectralPhase, z=softness(0..1), w=tumbleGlint
};

uint idHashU32(uint x)
{
    x ^= x >> 16u;
    x *= 0x7feb352du;
    x ^= x >> 15u;
    x *= 0x846ca68bu;
    x ^= x >> 16u;
    return x;
}

float4 idHash4(uint id)
{
    const uint h0 = idHashU32(id * 4u + 0u);
    const uint h1 = idHashU32(id * 4u + 1u);
    const uint h2 = idHashU32(id * 4u + 2u);
    const uint h3 = idHashU32(id * 4u + 3u);
    return float4(
        float(h0 & 0x00FFFFFFu) * (1.0f / 16777216.0f),
        float(h1 & 0x00FFFFFFu) * (1.0f / 16777216.0f),
        float(h2 & 0x00FFFFFFu) * (1.0f / 16777216.0f),
        float(h3 & 0x00FFFFFFu) * (1.0f / 16777216.0f));
}

VSIndoorDustOut idMakeDead()
{
    VSIndoorDustOut o;
    o.positionCS = float4(2.0f, 2.0f, 2.0f, 1.0f);
    o.uv = float2(0.0f, 0.0f);
    o.colorAndAlpha = float4(0.0f, 0.0f, 0.0f, 0.0f);
    o.fxParams = float4(0.0f, 0.0f, 0.0f, 0.0f);
    return o;
}

VSIndoorDustOut VSIndoorDust(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
{
    const uint moteCount = uint(max(uDustParams.y, 0.0f) + 0.5f);
    const uint flags = uint(uViewportAndFlags.w + 0.5f);
    if (instanceId >= moteCount || (flags & 4u) == 0u || uDustParams.x <= 1e-3f)
    {
        return idMakeDead();
    }

    // Two nested world-anchored periodic shells around the camera:
    // near shell (48%) for crisp close-up motes, mid shell (52%) for depth across sunlit rooms.
    const bool isNear = ((instanceId * 100u) < (moteCount * 48u));
    const float3 boxSize = isNear ? float3(5.6f, 5.6f, 3.8f) : float3(11.0f, 11.0f, 6.4f);
    const float4 r0 = idHash4(instanceId * 2u + 13u);
    const float4 r1 = idHash4(instanceId * 2u + 14u);
    const float t = uCamOriginAndTime.w;

    // Lively laminar indoor air-current drift (~2.8..7.5 cm/s) + gentle thermal rise/settle + two-harmonic curl sway.
    const float driftAng = r1.x * 6.2831853f;
    const float horizSpd = lerp(0.028f, 0.075f, r1.y);
    const float vertSpd = lerp(-0.012f, 0.028f, r1.z);
    const float3 basePos = (r0.xyz - 0.5f) * boxSize +
        float3(cos(driftAng) * horizSpd, sin(driftAng) * horizSpd, vertSpd) * t;
    const float3 relRaw = basePos - uCamOriginAndTime.xyz;
    const float3 relWrapped = relRaw - boxSize * floor(relRaw / boxSize + 0.5f);
    const float3 worldBase = uCamOriginAndTime.xyz + relWrapped;
    const float p0 = r0.x * 6.2831853f;
    const float p1 = r0.y * 6.2831853f;
    const float p2 = r0.z * 6.2831853f;
    const float3 sway = float3(
        sin(t * 0.48f + p0 + worldBase.z * 0.75f) * 0.14f + cos(t * 0.23f + p1) * 0.07f,
        cos(t * 0.42f + p1 + worldBase.x * 0.75f) * 0.14f + sin(t * 0.27f + p2) * 0.07f,
        sin(t * 0.34f + p2 + worldBase.y * 0.55f) * 0.08f + cos(t * 0.19f + p0) * 0.04f);
    const float3 posCamRel = relWrapped + sway;
    const float3 worldPos = uCamOriginAndTime.xyz + posCamRel;

    const float camDist = length(posCamRel);
    const float distFade = isNear
        ? (smoothstep(0.45f, 1.05f, camDist) * (1.0f - smoothstep(2.3f, 3.1f, camDist)))
        : (smoothstep(1.70f, 2.80f, camDist) * (1.0f - smoothstep(4.6f, 6.0f, camDist)));
    const float3 boxNorm = abs(relWrapped) / (0.5f * boxSize);
    const float edgeFade = 1.0f - smoothstep(0.74f, 0.98f, max(boxNorm.x, max(boxNorm.y, boxNorm.z)));
    const float shellFade = distFade * edgeFade;
    if (shellFade <= 0.008f)
    {
        return idMakeDead();
    }

    // Strict indoor gating: path-traced air-light grid first, roof shelter map fallback without PT.
    float airTrust = 0.0f;
    float airOpen = 1.0f;
    if ((flags & 2u) != 0u)
    {
        const float4 p4 = float4(posCamRel, 1.0f);
        const float aDepth = dot(uAirLightRow[2], p4);
        if (aDepth > 0.05f)
        {
            const float2 aUv = 0.5f + 0.5f * float2(dot(uAirLightRow[0], p4), -dot(uAirLightRow[1], p4)) / aDepth;
            const float oneCell = 1.0f / 48.0f;
            const float place = clamp(
                log2(max(aDepth, 0.25f) / 0.25f) / log2(96.0f / 0.25f), 0.5f * oneCell, 1.0f - 0.5f * oneCell);
            const float4 known = gAirLight3D.SampleLevel(sLinearClamp, float3(aUv, (9.0f + place) / 10.0f), 0.0f);
            airTrust = smoothstep(0.01f, 0.06f, known.x) * (1.0f - smoothstep(76.8f, 96.0f, aDepth));
            if (airTrust > 0.0f)
            {
                airOpen = saturate(known.w / known.x);
            }
        }
    }
    float underRoof = 0.0f;
    if ((flags & 1u) != 0u && uShelterParams.w > 1.0f)
    {
        const float2 suv = float2(
            (worldPos.x - uShelterParams.x) * (1.0f / 64.0f) + 0.5f,
            0.5f - (worldPos.y - uShelterParams.y) * (1.0f / 64.0f));
        const float inside = saturate((min(min(suv.x, suv.y), min(1.0f - suv.x, 1.0f - suv.y)) - 0.01f) * 8.0f);
        if (inside > 0.0f)
        {
            const float sd = gShelterDepth.SampleLevel(sPointClamp, suv, 0.0f);
            if (sd < 0.999f)
            {
                const float above = (uShelterParams.z - worldPos.z) - sd * uShelterParams.w;
                underRoof = inside * saturate(above * 4.0f) * (1.0f - smoothstep(15.0f, 40.0f, above));
            }
        }
    }
    const float open = lerp(1.0f - underRoof, airOpen, airTrust);
    const float indoorMask = smoothstep(0.55f, 0.12f, open);
    if (indoorMask <= 0.01f)
    {
        return idMakeDead();
    }

    const float4 centerClip = mul(uViewProj, float4(posCamRel, 1.0f));
    if (centerClip.w <= 0.15f)
    {
        return idMakeDead();
    }
    const float2 ndc = centerClip.xy / centerClip.w;
    const float2 uv = float2(0.5f + 0.5f * ndc.x, 0.5f - 0.5f * ndc.y);
    if (any(uv < -0.02f) || any(uv > 1.02f))
    {
        return idMakeDead();
    }

    // Read local beam scatter per metre from this frame's 3D froxel buffer (already CSM/projector/wall masked).
    // Use linear view depth (centerClip.w) to match the froxel grid slice layout accurately across the whole FOV,
    // and gate cleanly above faint room-bounce floor so motes only light up inside real sunbeams / lamp cones.
    const float froxelNear = max(uDustParams.z, 0.05f);
    const float froxelFar = max(uDustParams.w, froxelNear + 1.0f);
    const float viewDepth = clamp(centerClip.w, froxelNear, froxelFar);
    const float sliceW = saturate(log(viewDepth / froxelNear) / log(froxelFar / froxelNear));
    const float3 scatterPerM = max(gVolFogFroxel3D.SampleLevel(sLinearClamp, float3(saturate(uv), sliceW), 0.0f).rgb, 0.0f);
    const float beamLuma = dot(scatterPerM, float3(0.2126f, 0.7152f, 0.0722f));
    const float beamGate = smoothstep(0.00175f, 0.00580f, beamLuma);
    if (beamGate <= 0.005f)
    {
        return idMakeDead();
    }

    const float3 rayDir = posCamRel / max(camDist, 1e-4f);
    const float sunAlign = saturate(dot(rayDir, uSunDirAndVis.xyz)) * saturate(uSunDirAndVis.w);
    const float rotPhase = t * lerp(0.85f, 2.20f, r0.w) + r1.w * 6.2831853f;
    const float glintWave = pow(0.5f + 0.5f * sin(rotPhase), 2.5f);
    const float tumble = lerp(0.28f, 1.0f, glintWave);

    const float3 normHue = scatterPerM / max(beamLuma, 1e-6f);
    const float3 dustTint = lerp(float3(1.0f, 0.97f, 0.92f), min(normHue, float3(2.2f, 2.2f, 2.2f)), 0.76f);
    const float beamPower = pow(saturate(beamLuma / 0.0068f), 0.70f);
    const float intensity = uDustParams.x;
    const float hdrBoost = lerp(0.20f, 0.92f, beamPower) * (0.65f + 0.65f * glintWave) *
        lerp(0.65f, 1.20f, saturate(intensity * 0.65f));
    const float3 dustColor = dustTint * min(hdrBoost, 1.05f);
    const float alpha = saturate(indoorMask * shellFade * beamGate * tumble * saturate(intensity * 0.85f) * 0.44f);
    if (alpha <= 0.005f)
    {
        return idMakeDead();
    }

    // Subtle Mie diffraction/refraction glint on ~35% of motes tumbling in strong backlit beams.
    const float isCrystalline = smoothstep(0.62f, 0.92f, r1.w);
    const float strongBeam = smoothstep(0.0024f, 0.0072f, beamLuma);
    const float diffractAmt = isCrystalline * max(pow(sunAlign, 3.0f), strongBeam * 0.50f) * glintWave;

    const float worldRad = lerp(0.0018f, 0.0046f, r0.w * r0.w);
    const float nearBokeh = 1.0f - smoothstep(0.45f, 1.35f, camDist);
    const float pxRad = clamp(
        worldRad * (0.5f / max(uViewportAndFlags.y, 1e-5f)) / max(centerClip.w * 0.62f, 0.22f) + nearBokeh * 0.65f,
        0.85f, 2.20f);

    static const float2 kQuadCorners[6] = {
        float2(-1.0f, -1.0f),
        float2( 1.0f, -1.0f),
        float2(-1.0f,  1.0f),
        float2(-1.0f,  1.0f),
        float2( 1.0f, -1.0f),
        float2( 1.0f,  1.0f)
    };
    const float2 corner = kQuadCorners[vertexId % 6u];

    VSIndoorDustOut o;
    o.positionCS = centerClip;
    o.positionCS.xy += corner * (pxRad * 2.0f * uViewportAndFlags.xy * centerClip.w);
    o.uv = corner * 0.5f + 0.5f;
    o.colorAndAlpha = float4(dustColor, alpha);
    o.fxParams = float4(diffractAmt, rotPhase * 0.75f + r0.w * 6.2831853f, saturate(nearBokeh * 0.7f + 0.2f), glintWave);
    return o;
}

float4 PSIndoorDust(VSIndoorDustOut i) : SV_Target0
{
    if (i.colorAndAlpha.a <= 1e-3f)
    {
        discard;
    }
    const float2 p = i.uv * 2.0f - 1.0f;
    const float r2 = dot(p, p);
    if (r2 >= 1.0f)
    {
        discard;
    }

    const float2 depthUv = saturate(i.positionCS.xy * uViewportAndFlags.xy);
    const float sceneD = gSceneDepth.SampleLevel(sPointClamp, depthUv, 0.0f);
    const float depthMargin = (uViewportAndFlags.z > 0.5f)
        ? (i.positionCS.z - sceneD)
        : (sceneD - i.positionCS.z);
    if (depthMargin < 0.0f)
    {
        discard;
    }
    const float softD = saturate(depthMargin * 2200.0f);

    const float r = sqrt(r2);
    const float core = exp(-r2 * lerp(4.2f, 2.6f, i.fxParams.z)) + 0.10f * exp(-r2 * 1.40f);
    float3 col = i.colorAndAlpha.rgb * core;
    if (i.fxParams.x > 0.02f)
    {
        // Subtle optical chromatic dispersion / diffraction shimmer along the particle's tumble axis.
        const float ang = i.fxParams.y;
        const float2 axis = float2(cos(ang), sin(ang)) * 0.22f;
        const float rShift = exp(-dot(p - axis, p - axis) * 4.2f);
        const float bShift = exp(-dot(p + axis, p + axis) * 4.2f);
        const float3 dispTint = float3(rShift, core, bShift);
        const float3 spectral = 0.5f + 0.5f * cos(ang * 2.0f + r * 3.14159265f + float3(0.0f, 2.0943951f, 4.1887902f));
        const float halo = smoothstep(0.95f, 0.20f, r) * smoothstep(0.05f, 0.48f, r);
        const float3 prismCol = i.colorAndAlpha.rgb * lerp(dispTint, spectral * 1.15f, 0.35f * halo);
        col = lerp(col, prismCol, saturate(i.fxParams.x * 0.42f));
    }

    const float outA = saturate(i.colorAndAlpha.a * softD * smoothstep(1.0f, 0.10f, r));
    if (outA <= 0.004f)
    {
        discard;
    }
    return float4(max(col, 0.0f), outA);
}
)");
        return sNativeIndoorDustHlsl.c_str();
    }

    const char* firedodoGetNativeWeatherLightningHlsl() noexcept
    {
        static const char* const kNativeWeatherLightningHlsl = R"(
struct LightningSegment
{
    float4 p0AndWidth;    // xyz=worldStart, w=halfWidthM (or glow radiusM if kind>=2)
    float4 p1AndProgress; // xyz=worldEnd,   w=progressT [0..1] along strike
    float4 meta;          // x=brightnessScale, y=kind (0=trunk,1=branch,2=cloudGlow,3=groundGlow), z=segId, w=extra
};

cbuffer WeatherLightningCB : register(b0)
{
    row_major float4x4 uViewProj;
    float4 uCamOriginAndAge;     // xyz=camWorldPos, w=ageSec [0..0.72]
    float4 uViewportInvAndRevZ;  // xy=1/targetWH, z=reverseZ(0/1), w=boltSeedHash01
    float4 uBoltParams;          // x=distanceM, y=isCloudToGround(0/1), z=fogExtinction, w=segCount
};

Texture2D<float>                   gSceneDepth : register(t0);
StructuredBuffer<LightningSegment> gSegments   : register(t1);
SamplerState                       sPointClamp : register(s0);

struct VSLightningOut
{
    float4 positionCS : SV_Position;
    float2 uv         : TEXCOORD0;
    float4 style      : TEXCOORD1; // x=intensity, y=kind, z=distFogKeep, w=progressT
};

float evalBoltPhaseEnvelope(float age, float progressT, float kind, float seed01, out float outCoreBoost)
{
    outCoreBoost = 1.0f;
    if (age < 0.0f || age >= 0.72f)
    {
        return 0.0f;
    }
    // Cloud exit glow (kind == 2): ignites right at leader break and pulses with restrikes
    if (kind > 1.5f && kind < 2.5f)
    {
        const float leader = (age < 0.055f) ? (0.40f + 0.50f * saturate(age / 0.055f)) : 0.0f;
        const float r0 = (age >= 0.050f) ? exp(-max(age - 0.055f, 0.0f) * 11.0f) : 0.0f;
        const float r1 = (age >= 0.220f) ? (0.65f * exp(-(age - 0.220f) * 14.0f)) : 0.0f;
        const float r2 = (age >= 0.420f) ? (0.38f * exp(-(age - 0.420f) * 11.0f)) : 0.0f;
        return saturate(leader + r0 + r1 + r2);
    }
    // Ground / water impact burst (kind == 3): erupts right when stepped leader contacts ground!
    if (kind >= 2.5f)
    {
        if (age < 0.050f)
        {
            return 0.0f;
        }
        const float rise = saturate((age - 0.050f) / 0.012f);
        const float r0 = exp(-max(age - 0.055f, 0.0f) * 13.0f) * rise;
        const float r1 = (age >= 0.220f) ? (0.58f * exp(-(age - 0.220f) * 17.0f)) : 0.0f;
        return saturate(r0 + r1);
    }

    const bool isBranch = (kind > 0.5f);
    // Phase 1: Stepped Leader racing downward from cloud base (0.000..0.055s)
    if (age < 0.055f)
    {
        const float headT = saturate(age / 0.055f);
        if (progressT > headT)
        {
            return 0.0f;
        }
        const float tipSpark = exp(-max(headT - progressT, 0.0f) * 12.0f);
        outCoreBoost = 0.85f + tipSpark * 1.25f;
        return (isBranch ? 0.30f : 0.48f) + tipSpark * (isBranch ? 0.38f : 0.58f);
    }

    // Phase 2: Explosive Return Stroke (0.055..0.210s) + Phase 3: Ionized Restrike Flickers (0.210..0.720s)
    const float postAge = age - 0.055f;
    const float returnWave = exp(-postAge * (isBranch ? 18.0f : 12.5f));
    // Per-bolt randomized restrike timings along the hot ionized trunk
    const float rs1Time = 0.215f + seed01 * 0.045f;
    const float rs2Time = 0.405f + frac(seed01 * 3.71f) * 0.065f;
    const float rs1 = (age >= rs1Time)
        ? ((isBranch ? 0.24f : 0.80f) * exp(-(age - rs1Time) * (isBranch ? 24.0f : 16.5f)))
        : 0.0f;
    const float rs2 = (!isBranch && age >= rs2Time)
        ? (0.48f * exp(-(age - rs2Time) * 14.0f))
        : 0.0f;
    const float shimmer = 0.88f + 0.12f * sin(age * 165.0f + progressT * 19.0f + seed01 * 25.0f);
    const float fadeTail = saturate((0.72f - age) * 7.5f);
    outCoreBoost = 1.05f + returnWave * 0.95f;
    return saturate((returnWave + rs1 + rs2) * shimmer) * fadeTail;
}

VSLightningOut VSLightningBolt(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
{
    VSLightningOut o;
    o.positionCS = float4(0.0f, 0.0f, 0.0f, 0.0f);
    o.uv = float2(0.0f, 0.0f);
    o.style = float4(0.0f, 0.0f, 1.0f, 0.0f);

    const uint segCount = uint(uBoltParams.w + 0.5f);
    if (instanceId >= segCount)
    {
        return o;
    }

    const LightningSegment seg = gSegments[instanceId];
    const float age = uCamOriginAndAge.w;
    const float kind = seg.meta.y;
    const float progressT = seg.p1AndProgress.w;
    float coreBoost = 1.0f;
    const float env = evalBoltPhaseEnvelope(age, progressT, kind, uViewportInvAndRevZ.w, coreBoost);
    if (env <= 1e-4f)
    {
        return o;
    }

    const float3 camOrigin = uCamOriginAndAge.xyz;
    static const float2 kQuad[6] = {
        float2(-1.0f, 0.0f),
        float2( 1.0f, 0.0f),
        float2(-1.0f, 1.0f),
        float2(-1.0f, 1.0f),
        float2( 1.0f, 0.0f),
        float2( 1.0f, 1.0f)
    };
    const float2 corner = kQuad[vertexId % 6u];

    float3 vPosCamRel = float3(0.0f, 0.0f, 0.0f);
    float distToCam = max(uBoltParams.x, 1.0f);

    if (kind >= 1.5f)
    {
        // Volumetric camera-facing radial glow billboard (cloud break or ground/water impact)
        const float3 centerRel = seg.p0AndWidth.xyz - camOrigin;
        distToCam = max(length(centerRel), 1.0f);
        const float3 viewDir = centerRel / distToCam;
        const float3 side = (abs(viewDir.z) < 0.98f)
            ? normalize(cross(float3(0.0f, 0.0f, 1.0f), viewDir))
            : float3(1.0f, 0.0f, 0.0f);
        const float3 up = normalize(cross(viewDir, side));
        const float rad = seg.p0AndWidth.w * (0.85f + 0.35f * env);
        vPosCamRel = centerRel + side * (corner.x * rad) + up * ((corner.y * 2.0f - 1.0f) * rad);
    }
    else
    {
        // Camera-facing 3D lightning ribbon connecting p0 -> p1 with small overlap cap to prevent corner gaps
        const float3 p0Rel = seg.p0AndWidth.xyz - camOrigin;
        const float3 p1Rel = seg.p1AndProgress.xyz - camOrigin;
        const float3 segVec = p1Rel - p0Rel;
        const float segLen = max(length(segVec), 1e-3f);
        const float3 segDir = segVec / segLen;
        const float3 midRel = 0.5f * (p0Rel + p1Rel);
        distToCam = max(length(midRel), 1.0f);
        const float3 viewDir = midRel / distToCam;
        float3 side = cross(segDir, viewDir);
        const float sideLenSq = dot(side, side);
        side = (sideLenSq > 1e-6f) ? (side * rsqrt(sideLenSq)) : float3(1.0f, 0.0f, 0.0f);

        // Enforce minimum screen-space width so distant bolts stay crisp & unbroken without pixel-aliasing
        const float4 midClip = mul(uViewProj, float4(midRel, 1.0f));
        const float clipW = max(abs(midClip.w), 1.0f);
        const float minPx = (kind < 0.5f) ? 4.6f : 2.5f;
        const float minWorldHalfW = clipW * uViewportInvAndRevZ.y * minPx;
        const float halfW = max(seg.p0AndWidth.w, minWorldHalfW) * (0.82f + 0.42f * env);

        const float capOverlap = min(halfW * 0.45f, segLen * 0.25f);
        const float3 endPos = lerp(p0Rel - segDir * capOverlap, p1Rel + segDir * capOverlap, corner.y);
        vPosCamRel = endPos + side * (corner.x * halfW);
    }

    float4 clipPos = mul(uViewProj, float4(vPosCamRel, 1.0f));
    if (clipPos.w > 0.0f)
    {
        // Keep distant storm bolts strictly inside the far clip boundary even at low SL Draw Distance
        // (64-256m) so hardware far-clipping never erases bolts against the sky, while foreground
        // buildings/terrain/trees (depth >> 2e-6) still occlude bolts cleanly in PSLightningBolt.
        if (uViewportInvAndRevZ.z > 0.5f)
        {
            clipPos.z = max(clipPos.z, 2e-6f * clipPos.w);
        }
        else
        {
            clipPos.z = min(clipPos.z, (1.0f - 2e-6f) * clipPos.w);
        }
    }
    o.positionCS = clipPos;
    o.uv = float2(corner.x * 0.5f + 0.5f, corner.y);
    const float fogKeep = lerp(0.62f, 1.0f, exp(-min(distToCam * max(uBoltParams.z, 0.0f) * 0.30f, 3.0f)));
    o.style = float4(env * seg.meta.x * coreBoost, kind, fogKeep, progressT);
    return o;
}

float4 PSLightningBolt(VSLightningOut i) : SV_Target0
{
    const float intensity = i.style.x;
    if (intensity <= 1e-4f)
    {
        discard;
    }

    // Exact scene-depth occlusion against render-res world depth (buildings, roofs, mountains, islands, palms)
    const float2 depthUv = saturate(i.positionCS.xy * uViewportInvAndRevZ.xy);
    const float sceneD = gSceneDepth.SampleLevel(sPointClamp, depthUv, 0.0f);
    if (uViewportInvAndRevZ.z > 0.5f)
    {
        if (i.positionCS.z < sceneD)
        {
            discard;
        }
    }
    else
    {
        if (i.positionCS.z > sceneD)
        {
            discard;
        }
    }

    const float kind = i.style.y;
    const float fogKeep = i.style.z;
    if (kind >= 1.5f)
    {
        // Radial volumetric glow for cloud exit burst (kind==2) or ground/water strike impact (kind==3)
        const float2 p = i.uv * 2.0f - 1.0f;
        const float r = length(p);
        if (r >= 1.0f)
        {
            discard;
        }
        const float falloff = pow(saturate(1.0f - r), (kind > 2.5f) ? 2.8f : 2.1f);
        const float hotCenter = exp(-r * r * 10.0f);
        const float3 glowCol = (kind > 2.5f)
            ? (float3(0.70f, 0.84f, 1.0f) * falloff * 5.5f + float3(1.0f, 0.99f, 1.0f) * hotCenter * 12.0f)
            : (float3(0.42f, 0.56f, 0.96f) * falloff * 2.6f + float3(0.86f, 0.92f, 1.0f) * hotCenter * 3.8f);
        return float4(glowCol * intensity * fogKeep, 0.0f);
    }

    // Plasma bolt ribbon cross-section: blinding white HDR core + electric violet-blue corona + soft halo
    const float d = abs(i.uv.x * 2.0f - 1.0f);
    const float core   = exp(-d * d * 28.0f);
    const float sheath = exp(-d * d * 5.2f);
    const float halo   = pow(saturate(1.0f - d), 2.4f);

    const float3 coreRgb   = float3(1.00f, 0.99f, 1.00f) * (core * 32.0f);
    const float3 sheathRgb = float3(0.48f, 0.74f, 1.00f) * (sheath * 8.5f * fogKeep);
    const float3 haloRgb   = float3(0.32f, 0.48f, 0.98f) * (halo * 2.2f * fogKeep);
    const float3 hdrRgb    = (coreRgb + sheathRgb + haloRgb) * intensity;
    return float4(max(hdrRgb, 0.0f), 0.0f);
}
)";
        return kNativeWeatherLightningHlsl;
    }

    namespace
    {
        constexpr U32 kSnowAtlasDim = 256u;
        constexpr U32 kSnowAtlasMips = 9u; // 256 -> 128 -> 64 -> 32 -> 16 -> 8 -> 4 -> 2 -> 1

        // Deterministic fallback 256x256 2x2 snowflake atlas if weather_snowflakes_atlas.png is missing.
        void buildFallbackSnowAtlas256(std::vector<std::uint8_t>& outPixels) noexcept
        {
            outPixels.assign(static_cast<std::size_t>(kSnowAtlasDim) * kSnowAtlasDim, 0u);
            auto evalFlake = [](int tileIdx, float nx, float ny) noexcept -> float {
                const float r = std::sqrt(nx * nx + ny * ny);
                if (r >= 0.90f) return 0.0f;
                const float border = std::clamp((0.90f - r) / 0.14f, 0.0f, 1.0f);
                if (tileIdx < 2)
                {
                    const float ang = std::atan2(ny, nx);
                    const float sector = 1.04719755f; // pi/3
                    float am = std::fmod(ang + sector * 0.5f + 6.2831853f, sector) - sector * 0.5f;
                    am = std::fabs(am);
                    const float px = r * std::cos(am);
                    const float py = r * std::sin(am);
                    const float armW = (tileIdx == 0) ? 0.065f : 0.115f;
                    const float armD = std::max(0.0f, 1.0f - py / armW) * std::clamp((0.76f - px) / 0.14f, 0.0f, 1.0f);
                    const float core = std::clamp(1.0f - r / ((tileIdx == 0) ? 0.24f : 0.36f), 0.0f, 1.0f);
                    const float halo = std::pow(std::clamp(1.0f - r / 0.80f, 0.0f, 1.0f), 2.2f) * 0.35f;
                    return std::clamp(std::max(armD, core) + halo, 0.0f, 1.0f) * border;
                }
                const float wob = 0.12f * std::sin(nx * 5.0f + float(tileIdx) * 2.1f) * std::cos(ny * 5.0f - 1.3f);
                const float clump = std::pow(std::clamp(1.0f - (r + wob) / 0.72f, 0.0f, 1.0f), 1.55f);
                return clump * border;
            };
            for (U32 y = 0u; y < kSnowAtlasDim; ++y)
            {
                const int ty = (y >= 128u) ? 1 : 0;
                const float ny = (static_cast<float>(y % 128u) + 0.5f) * (2.0f / 128.0f) - 1.0f;
                for (U32 x = 0u; x < kSnowAtlasDim; ++x)
                {
                    const int tx = (x >= 128u) ? 1 : 0;
                    const float nx = (static_cast<float>(x % 128u) + 0.5f) * (2.0f / 128.0f) - 1.0f;
                    const float v = evalFlake(ty * 2 + tx, nx, ny);
                    outPixels[static_cast<std::size_t>(y) * kSnowAtlasDim + x] =
                        static_cast<std::uint8_t>(std::clamp(v * 255.0f + 0.5f, 0.0f, 255.0f));
                }
            }
        }

        // Load LGPL 256x256 snowflake PNG atlas (user settings override -> skins/default/textures -> fallback).
        bool loadSnowAtlasPngTo256R8(std::vector<std::uint8_t>& outPixels) noexcept
        {
            if (!gDirUtilp)
            {
                return false;
            }
            const std::string candidates[2] = {
                gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "weather_snowflakes_atlas.png"),
                gDirUtilp->getExpandedFilename(LL_PATH_SKINS, "default/textures", "weather_snowflakes_atlas.png")
            };
            for (const std::string& path : candidates)
            {
                if (path.empty()) continue;
                try
                {
                    LLPointer<LLImagePNG> pngImg = new LLImagePNG;
                    LLPointer<LLImageRaw> rawImg = new LLImageRaw;
                    if (!pngImg->load(path) || !pngImg->decode(rawImg, 0.0f))
                    {
                        continue;
                    }
                    const U8* src = rawImg->getData();
                    const S32 w = rawImg->getWidth();
                    const S32 h = rawImg->getHeight();
                    const S32 c = rawImg->getComponents();
                    if (!src || w <= 0 || h <= 0 || c <= 0)
                    {
                        continue;
                    }
                    auto sampleAlpha = [src, w, h, c](S32 sx, S32 sy) noexcept -> float {
                        const S32 cx = std::clamp(sx, 0, w - 1);
                        // LLImageRaw stores PNG rows bottom-up (OpenGL convention); flip to top-down D3D12 UV.
                        const S32 cy = std::clamp((h - 1) - sy, 0, h - 1);
                        const U8* p = src + (static_cast<std::size_t>(cy) * static_cast<std::size_t>(w) + static_cast<std::size_t>(cx)) * static_cast<std::size_t>(c);
                        if (c == 4 || c == 2) return static_cast<float>(p[c - 1]) * (1.0f / 255.0f);
                        if (c == 1) return static_cast<float>(p[0]) * (1.0f / 255.0f);
                        return static_cast<float>(std::max({p[0], p[1], p[2]})) * (1.0f / 255.0f);
                    };
                    outPixels.assign(static_cast<std::size_t>(kSnowAtlasDim) * kSnowAtlasDim, 0u);
                    if (w == static_cast<S32>(kSnowAtlasDim) && h == static_cast<S32>(kSnowAtlasDim))
                    {
                        for (U32 y = 0u; y < kSnowAtlasDim; ++y)
                        {
                            for (U32 x = 0u; x < kSnowAtlasDim; ++x)
                            {
                                const float v = sampleAlpha(static_cast<S32>(x), static_cast<S32>(y));
                                outPixels[static_cast<std::size_t>(y) * kSnowAtlasDim + x] =
                                    static_cast<std::uint8_t>(std::clamp(v * 255.0f + 0.5f, 0.0f, 255.0f));
                            }
                        }
                    }
                    else
                    {
                        for (U32 y = 0u; y < kSnowAtlasDim; ++y)
                        {
                            const float fy = ((static_cast<float>(y) + 0.5f) / static_cast<float>(kSnowAtlasDim)) * static_cast<float>(h) - 0.5f;
                            const S32 y0 = static_cast<S32>(std::floor(fy));
                            const float wy = fy - static_cast<float>(y0);
                            for (U32 x = 0u; x < kSnowAtlasDim; ++x)
                            {
                                const float fx = ((static_cast<float>(x) + 0.5f) / static_cast<float>(kSnowAtlasDim)) * static_cast<float>(w) - 0.5f;
                                const S32 x0 = static_cast<S32>(std::floor(fx));
                                const float wx = fx - static_cast<float>(x0);
                                const float v00 = sampleAlpha(x0, y0);
                                const float v10 = sampleAlpha(x0 + 1, y0);
                                const float v01 = sampleAlpha(x0, y0 + 1);
                                const float v11 = sampleAlpha(x0 + 1, y0 + 1);
                                const float v = (v00 * (1.0f - wx) + v10 * wx) * (1.0f - wy) +
                                                (v01 * (1.0f - wx) + v11 * wx) * wy;
                                outPixels[static_cast<std::size_t>(y) * kSnowAtlasDim + x] =
                                    static_cast<std::uint8_t>(std::clamp(v * 255.0f + 0.5f, 0.0f, 255.0f));
                            }
                        }
                    }
                    return true;
                }
                catch (...)
                {
                }
            }
            return false;
        }

        bool ensureAndUploadWeatherSnowAtlasLocked(
            FiredodoD3D12NativeCutoverState& st,
            DirectNativeNextGenState& ng,
            ID3D12GraphicsCommandList* cmdList,
            D3D12FramePerfStats& perf) noexcept
        {
            if (ng.weatherSnowAtlasUploaded && ng.weatherSnowAtlasD3D12 != nullptr)
            {
                return true;
            }
            ID3D12Device* dev = st.directPresentDevice;
            if (!dev || !cmdList)
            {
                return false;
            }

            D3D12_RESOURCE_DESC texDesc = {};
            texDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            texDesc.Width = kSnowAtlasDim;
            texDesc.Height = kSnowAtlasDim;
            texDesc.DepthOrArraySize = 1u;
            texDesc.MipLevels = static_cast<UINT16>(kSnowAtlasMips);
            texDesc.Format = DXGI_FORMAT_R8_UNORM;
            texDesc.SampleDesc.Count = 1u;
            texDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
            texDesc.Flags = D3D12_RESOURCE_FLAG_NONE;

            if (!ng.weatherSnowAtlasD3D12)
            {
                D3D12_HEAP_PROPERTIES defHeap = {};
                defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
                defHeap.CreationNodeMask = 1u;
                defHeap.VisibleNodeMask = 1u;
                if (FAILED(dev->CreateCommittedResource(
                        &defHeap, D3D12_HEAP_FLAG_NONE, &texDesc,
                        D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                        IID_PPV_ARGS(&ng.weatherSnowAtlasD3D12))) ||
                    !ng.weatherSnowAtlasD3D12)
                {
                    return false;
                }
                (void)ng.weatherSnowAtlasD3D12->SetName(L"Firedodo_WeatherSnowflakeAtlas256_R8");
            }

            D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprints[kSnowAtlasMips] = {};
            UINT numRows[kSnowAtlasMips] = {};
            UINT64 rowSizes[kSnowAtlasMips] = {};
            UINT64 totalUploadBytes = 0u;
            dev->GetCopyableFootprints(
                &texDesc, 0u, kSnowAtlasMips, 0u, footprints, numRows, rowSizes, &totalUploadBytes);
            if (totalUploadBytes == 0u)
            {
                return false;
            }

            if (!ng.weatherSnowAtlasUpload)
            {
                D3D12_HEAP_PROPERTIES upHeap = {};
                upHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
                upHeap.CreationNodeMask = 1u;
                upHeap.VisibleNodeMask = 1u;
                D3D12_RESOURCE_DESC upDesc = {};
                upDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                upDesc.Width = totalUploadBytes;
                upDesc.Height = 1u;
                upDesc.DepthOrArraySize = 1u;
                upDesc.MipLevels = 1u;
                upDesc.Format = DXGI_FORMAT_UNKNOWN;
                upDesc.SampleDesc.Count = 1u;
                upDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                if (FAILED(dev->CreateCommittedResource(
                        &upHeap, D3D12_HEAP_FLAG_NONE, &upDesc,
                        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                        IID_PPV_ARGS(&ng.weatherSnowAtlasUpload))) ||
                    !ng.weatherSnowAtlasUpload)
                {
                    return false;
                }
                (void)ng.weatherSnowAtlasUpload->SetName(L"Firedodo_WeatherSnowflakeAtlasUpload");
            }

            std::vector<std::uint8_t> mipBuf;
            if (!loadSnowAtlasPngTo256R8(mipBuf))
            {
                buildFallbackSnowAtlas256(mipBuf);
            }

            void* mapped = nullptr;
            const D3D12_RANGE readNone{0u, 0u};
            if (FAILED(ng.weatherSnowAtlasUpload->Map(0u, &readNone, &mapped)) || !mapped)
            {
                return false;
            }
            auto* dstBase = static_cast<std::uint8_t*>(mapped);
            std::memset(dstBase, 0, static_cast<std::size_t>(totalUploadBytes));

            std::vector<std::uint8_t> curMip = std::move(mipBuf);
            std::vector<std::uint8_t> nextMip;
            U32 curDim = kSnowAtlasDim;
            for (U32 m = 0u; m < kSnowAtlasMips; ++m)
            {
                const auto& fp = footprints[m];
                for (U32 y = 0u; y < curDim; ++y)
                {
                    std::memcpy(
                        dstBase + fp.Offset + static_cast<std::size_t>(y) * fp.Footprint.RowPitch,
                        curMip.data() + static_cast<std::size_t>(y) * curDim,
                        curDim);
                }
                if (m + 1u < kSnowAtlasMips)
                {
                    const U32 nextDim = std::max<U32>(1u, curDim >> 1u);
                    nextMip.resize(static_cast<std::size_t>(nextDim) * nextDim);
                    for (U32 ny = 0u; ny < nextDim; ++ny)
                    {
                        const U32 sy0 = std::min<U32>(ny * 2u, curDim - 1u);
                        const U32 sy1 = std::min<U32>(sy0 + 1u, curDim - 1u);
                        for (U32 nx = 0u; nx < nextDim; ++nx)
                        {
                            const U32 sx0 = std::min<U32>(nx * 2u, curDim - 1u);
                            const U32 sx1 = std::min<U32>(sx0 + 1u, curDim - 1u);
                            const U32 sum =
                                static_cast<U32>(curMip[static_cast<std::size_t>(sy0) * curDim + sx0]) +
                                static_cast<U32>(curMip[static_cast<std::size_t>(sy0) * curDim + sx1]) +
                                static_cast<U32>(curMip[static_cast<std::size_t>(sy1) * curDim + sx0]) +
                                static_cast<U32>(curMip[static_cast<std::size_t>(sy1) * curDim + sx1]);
                            nextMip[static_cast<std::size_t>(ny) * nextDim + nx] =
                                static_cast<std::uint8_t>((sum + 2u) >> 2u);
                        }
                    }
                    curMip.swap(nextMip);
                    curDim = nextDim;
                }
            }
            ng.weatherSnowAtlasUpload->Unmap(0u, nullptr);

            for (U32 m = 0u; m < kSnowAtlasMips; ++m)
            {
                D3D12_TEXTURE_COPY_LOCATION dstLoc = {};
                dstLoc.pResource = ng.weatherSnowAtlasD3D12;
                dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                dstLoc.SubresourceIndex = m;

                D3D12_TEXTURE_COPY_LOCATION srcLoc = {};
                srcLoc.pResource = ng.weatherSnowAtlasUpload;
                srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                srcLoc.PlacedFootprint = footprints[m];

                cmdList->CopyTextureRegion(&dstLoc, 0u, 0u, 0u, &srcLoc, nullptr);
            }

            D3D12_RESOURCE_BARRIER toSrv = {};
            toSrv.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            toSrv.Transition.pResource = ng.weatherSnowAtlasD3D12;
            toSrv.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            toSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
            toSrv.Transition.StateAfter =
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            cmdList->ResourceBarrier(1u, &toSrv);
            ++perf.resourceBarrierCalls;
            ++perf.resourceTransitionsCount;
            ng.weatherSnowAtlasUploaded = true;
            return true;
        }

        constexpr U32 kShelterDim = 512u;
        constexpr U32 kSkyOpennessMip = 1u; // half a metre a step, three layers of 128 x 128 and the roofs further away
        constexpr float kShelterHalfSpanM = 32.0f;
        constexpr float kShelterTopOffsetM = 96.0f;
        constexpr float kShelterRangeZM = 192.0f;
        // 16-byte GPU-reduced shelter audio stats {underRoof, enclosure, roofDistM, valid} in 256B aligned buffer.
        constexpr U32 kShelterAudioBufBytes = 256u;

        struct ShelterAudioProbeConstsCpu
        {
            S32 camTexX;
            S32 camTexY;
            S32 shelterDim;
            S32 pad0;
            float camZ;
            float topZ;
            float rangeZ;
            float pad1;
        };
        static_assert(sizeof(ShelterAudioProbeConstsCpu) == 32u);

        struct ShelterMergeConstsCpu
        {
            std::array<float, 16> mainViewProj;
            std::array<float, 4> anchorAndTopZ;
            std::array<float, 4> camOriginAndRangeZ;
            std::array<S32, 4> shiftAndFlags;
        };
        static_assert(sizeof(ShelterMergeConstsCpu) == 112u);

        // Both use the root signature of the shelter merge, which has room for 112 bytes.
        struct SeaBedSquareConstsCpu
        {
            std::array<float, 16> viewProj;
            std::array<float, 4> square;
            std::array<S32, 4> spot;
        };
        static_assert(sizeof(SeaBedSquareConstsCpu) == 96u);
        struct SeaLandConstsCpu
        {
            std::array<std::array<S32, 4>, 2> maps;
            std::array<S32, 2> first;
            std::array<U32, 2> holding;
            float waterZ;
        };
        static_assert(sizeof(SeaLandConstsCpu) == 52u);

        void harvestShelterAudioReadbackSlot(
            DirectNativeNextGenState& ng,
            U32 slot) noexcept
        {
            const U32 s = slot % 3u;
            if (!ng.weatherShelterReadbackValid[s] || !ng.weatherShelterReadbackMapped[s])
            {
                return;
            }
            const auto* stats = static_cast<const float*>(ng.weatherShelterReadbackMapped[s]);
            const auto* statsU32 = static_cast<const U32*>(ng.weatherShelterReadbackMapped[s]);
            if (statsU32[3] == 0u)
            {
                return;
            }
            const float uRoof = std::isfinite(stats[0]) ? std::clamp(stats[0], 0.0f, 1.0f) : 0.0f;
            const float enc   = std::isfinite(stats[1]) ? std::clamp(stats[1], 0.0f, 1.0f) : 0.0f;
            const float rDist = std::isfinite(stats[2]) ? std::clamp(stats[2], 0.5f, 32.0f) : 32.0f;
            ng.weatherAudioUnderRoof.store(uRoof, std::memory_order_relaxed);
            ng.weatherAudioEnclosure.store(enc, std::memory_order_relaxed);
            ng.weatherAudioRoofDistM.store(rDist, std::memory_order_relaxed);
            firedodo_weather::publishWeatherAudioShelterMetrics(uRoof, enc, rDist);
        }

        struct WeatherPrecipRootCbCpu
        {
            std::array<float, 16> viewProj;
            std::array<float, 4> camOriginAndTime;
            std::array<float, 4> windAndFall;
            std::array<float, 4> rainTintAndSize;
            std::array<float, 4> camVelAndShutter;
            std::array<float, 4> boxSizeAndNearFade;
            std::array<float, 4> snowParams;
            std::array<float, 4> shelterParams;
            std::array<float, 4> frontOriginAndDir;
            std::array<float, 4> frontStateAndFlags;
            std::array<float, 4> viewportInvAndRevZ;
            std::array<float, 4> precipDrift;
        };
        static_assert(sizeof(WeatherPrecipRootCbCpu) == 240u, "WeatherPrecipRootCbCpu must be 60 DWORDs (240B)");

        struct WeatherLightningRootCbCpu
        {
            std::array<float, 16> viewProj;
            std::array<float, 4> camOriginAndAge;
            std::array<float, 4> viewportInvAndRevZ;
            std::array<float, 4> boltParams;
        };
        static_assert(sizeof(WeatherLightningRootCbCpu) == 112u, "WeatherLightningRootCbCpu must be 28 DWORDs (112B)");

        struct LightningSegmentCpu
        {
            float p0[3];
            float width;
            float p1[3];
            float progress;
            float brightness;
            float kind;
            float segId;
            float extra;
        };
        static_assert(sizeof(LightningSegmentCpu) == 48u, "LightningSegmentCpu must match HLSL LightningSegment (48B)");
        constexpr U32 kMaxLightningSegments = 256u;

        // Builds a 3D fractal branched lightning bolt via recursive midpoint displacement (runs once per boltId).
        void buildProceduralLightningSegments(
            U64 boltId,
            const std::array<float, 3>& startWorld,
            const std::array<float, 3>& endWorld,
            bool isCloudToGround,
            std::array<float, 256u * 12u>& outData,
            U32& outCount) noexcept
        {
            outCount = 0u;
            std::uint32_t rng = static_cast<std::uint32_t>(boltId * 2654435761u) ^ 0x9E3779B9u;
            if (rng == 0u) rng = 0x13579BDFu;
            auto nextF = [&rng]() noexcept -> float {
                rng ^= (rng << 13u);
                rng ^= (rng >> 17u);
                rng ^= (rng << 5u);
                return static_cast<float>(rng & 0x00FFFFFFu) * (1.0f / 16777216.0f);
            };
            auto nextSigned = [&nextF]() noexcept -> float {
                return nextF() * 2.0f - 1.0f;
            };

            auto pushSeg = [&](const std::array<float, 3>& a,
                               const std::array<float, 3>& b,
                               float widthM,
                               float progressT,
                               float bright,
                               float kind) noexcept {
                if (outCount >= kMaxLightningSegments) return;
                LightningSegmentCpu s{};
                s.p0[0] = a[0]; s.p0[1] = a[1]; s.p0[2] = a[2]; s.width = widthM;
                s.p1[0] = b[0]; s.p1[1] = b[1]; s.p1[2] = b[2]; s.progress = progressT;
                s.brightness = bright; s.kind = kind; s.segId = static_cast<float>(outCount); s.extra = 0.0f;
                std::memcpy(&outData[static_cast<std::size_t>(outCount) * 12u], &s, sizeof(s));
                ++outCount;
            };

            auto makeOrthonormalBasis = [](const std::array<float, 3>& dir,
                                           std::array<float, 3>& outU,
                                           std::array<float, 3>& outV) noexcept {
                const float ax = std::fabs(dir[0]);
                const float ay = std::fabs(dir[1]);
                const float az = std::fabs(dir[2]);
                const std::array<float, 3> ref = (az < 0.90f)
                    ? std::array<float, 3>{0.0f, 0.0f, 1.0f}
                    : ((ax < ay) ? std::array<float, 3>{1.0f, 0.0f, 0.0f} : std::array<float, 3>{0.0f, 1.0f, 0.0f});
                outU = {
                    dir[1] * ref[2] - dir[2] * ref[1],
                    dir[2] * ref[0] - dir[0] * ref[2],
                    dir[0] * ref[1] - dir[1] * ref[0]};
                const float uLen = std::sqrt(outU[0] * outU[0] + outU[1] * outU[1] + outU[2] * outU[2]);
                if (uLen > 1e-5f)
                {
                    outU[0] /= uLen; outU[1] /= uLen; outU[2] /= uLen;
                }
                else
                {
                    outU = {1.0f, 0.0f, 0.0f};
                }
                outV = {
                    dir[1] * outU[2] - dir[2] * outU[1],
                    dir[2] * outU[0] - dir[0] * outU[2],
                    dir[0] * outU[1] - dir[1] * outU[0]};
            };

            // Recursive midpoint-displacement polyline builder (N = 2^levels segments)
            auto buildDisplacedChain = [&](const std::array<float, 3>& pStart,
                                           const std::array<float, 3>& pEnd,
                                           int levels,
                                           float jitterRatio,
                                           std::vector<std::array<float, 3>>& outPts) {
                const std::size_t nSegs = std::size_t{1u} << static_cast<unsigned>(levels);
                outPts.resize(nSegs + 1u);
                outPts[0] = pStart;
                outPts[nSegs] = pEnd;

                const float dx = pEnd[0] - pStart[0];
                const float dy = pEnd[1] - pStart[1];
                const float dz = pEnd[2] - pStart[2];
                const float span = std::max(std::sqrt(dx * dx + dy * dy + dz * dz), 1.0f);
                const std::array<float, 3> axis = {dx / span, dy / span, dz / span};
                std::array<float, 3> bU{}, bV{};
                makeOrthonormalBasis(axis, bU, bV);

                float amp = span * jitterRatio;
                for (int lv = 0; lv < levels; ++lv)
                {
                    const std::size_t step = nSegs >> static_cast<unsigned>(lv);
                    const std::size_t half = step >> 1u;
                    for (std::size_t i = 0u; i < nSegs; i += step)
                    {
                        const auto& a = outPts[i];
                        const auto& b = outPts[i + step];
                        const float jU = nextSigned() * amp;
                        const float jV = nextSigned() * amp;
                        outPts[i + half] = {
                            0.5f * (a[0] + b[0]) + bU[0] * jU + bV[0] * jV,
                            0.5f * (a[1] + b[1]) + bU[1] * jU + bV[1] * jV,
                            0.5f * (a[2] + b[2]) + bU[2] * jU + bV[2] * jV};
                    }
                    amp *= 0.56f;
                }
            };

            // 1. Main Trunk (32 segments = 5 levels of 3D midpoint displacement)
            std::vector<std::array<float, 3>> trunkPts;
            buildDisplacedChain(startWorld, endWorld, 5, isCloudToGround ? 0.17f : 0.21f, trunkPts);
            const std::size_t trunkSegs = trunkPts.size() - 1u;
            for (std::size_t i = 0u; i < trunkSegs; ++i)
            {
                const float t = static_cast<float>(i) / static_cast<float>(trunkSegs);
                const float w = (isCloudToGround ? 1.15f : 0.95f) * (1.0f - 0.30f * t);
                pushSeg(trunkPts[i], trunkPts[i + 1u], w, t, 1.0f, 0.0f);
            }

            // 2. Primary Branches (5..7 jagged forks sprouting off trunk vertices) + Secondary Twigs
            const float dx = endWorld[0] - startWorld[0];
            const float dy = endWorld[1] - startWorld[1];
            const float dz = endWorld[2] - startWorld[2];
            const float trunkLen = std::max(std::sqrt(dx * dx + dy * dy + dz * dz), 10.0f);
            const std::array<float, 3> trunkDir = {dx / trunkLen, dy / trunkLen, dz / trunkLen};
            std::array<float, 3> tU{}, tV{};
            makeOrthonormalBasis(trunkDir, tU, tV);

            const int numBranches = 5 + static_cast<int>(nextF() * 3.0f); // 5..7 branches
            for (int bi = 0; bi < numBranches; ++bi)
            {
                const std::size_t anchorIdx = 3u + static_cast<std::size_t>(nextF() * 20.0f); // along upper/mid 72%
                const float parentT = static_cast<float>(anchorIdx) / static_cast<float>(trunkSegs);
                const auto& origin = trunkPts[anchorIdx];

                const float ang = nextF() * 6.2831853f;
                const float spread = 0.45f + nextF() * 0.55f;
                const float forwardComp = isCloudToGround ? (0.65f + nextF() * 0.35f) : (0.35f + nextF() * 0.55f);
                std::array<float, 3> bDir = {
                    trunkDir[0] * forwardComp + (tU[0] * std::cos(ang) + tV[0] * std::sin(ang)) * spread,
                    trunkDir[1] * forwardComp + (tU[1] * std::cos(ang) + tV[1] * std::sin(ang)) * spread,
                    trunkDir[2] * forwardComp + (tU[2] * std::cos(ang) + tV[2] * std::sin(ang)) * spread};
                const float bDirLen = std::max(std::sqrt(bDir[0] * bDir[0] + bDir[1] * bDir[1] + bDir[2] * bDir[2]), 1e-4f);
                bDir[0] /= bDirLen; bDir[1] /= bDirLen; bDir[2] /= bDirLen;

                const float bLen = trunkLen * (0.20f + nextF() * 0.28f) * (1.0f - parentT * 0.45f);
                const std::array<float, 3> bEnd = {
                    origin[0] + bDir[0] * bLen,
                    origin[1] + bDir[1] * bLen,
                    std::max(endWorld[2] + 8.0f, origin[2] + bDir[2] * bLen)};

                std::vector<std::array<float, 3>> branchPts;
                buildDisplacedChain(origin, bEnd, 3, 0.22f, branchPts); // 8 segments
                const std::size_t bSegs = branchPts.size() - 1u;
                for (std::size_t si = 0u; si < bSegs; ++si)
                {
                    const float lt = static_cast<float>(si) / static_cast<float>(bSegs);
                    const float prog = std::min(0.99f, parentT + lt * 0.32f);
                    const float w = (0.58f - 0.38f * lt) * (1.0f - 0.25f * parentT);
                    const float br = (0.72f - 0.44f * lt);
                    pushSeg(branchPts[si], branchPts[si + 1u], w, prog, br, 1.0f);
                }

                // Secondary hairline twig off mid-branch for authentic fractal branching
                if ((bi & 1) == 0 && branchPts.size() > 4u)
                {
                    const auto& twOrigin = branchPts[3u];
                    const float twAng = ang + ((nextF() < 0.5f) ? 0.85f : -0.85f);
                    const float twLen = bLen * (0.36f + nextF() * 0.24f);
                    const std::array<float, 3> twEnd = {
                        twOrigin[0] + (trunkDir[0] * 0.55f + tU[0] * std::cos(twAng) * 0.7f + tV[0] * std::sin(twAng) * 0.7f) * twLen,
                        twOrigin[1] + (trunkDir[1] * 0.55f + tU[1] * std::cos(twAng) * 0.7f + tV[1] * std::sin(twAng) * 0.7f) * twLen,
                        std::max(endWorld[2] + 12.0f, twOrigin[2] + trunkDir[2] * twLen * 0.65f)};
                    std::vector<std::array<float, 3>> twPts;
                    buildDisplacedChain(twOrigin, twEnd, 2, 0.24f, twPts); // 4 segments
                    for (std::size_t ti = 0u; ti + 1u < twPts.size(); ++ti)
                    {
                        const float lt = static_cast<float>(ti) / 4.0f;
                        const float prog = std::min(0.99f, parentT + 0.14f + lt * 0.22f);
                        pushSeg(twPts[ti], twPts[ti + 1u], 0.24f - 0.12f * lt, prog, 0.42f - 0.22f * lt, 1.0f);
                    }
                }
            }

            // 3. Volumetric cloud-base exit burst billboard (kind == 2)
            pushSeg(startWorld, startWorld, 72.0f, 0.0f, 1.0f, 2.0f);

            // 4. Volumetric ground/water strike impact flash billboard (kind == 3, CG bolts only)
            if (isCloudToGround)
            {
                const std::array<float, 3> impactPos = {endWorld[0], endWorld[1], endWorld[2] + 6.0f};
                pushSeg(impactPos, impactPos, 34.0f, 1.0f, 1.0f, 3.0f);
            }
        }

        bool ensureDirectNativeWeatherLightningPipelinesLocked(
            FiredodoD3D12NativeCutoverState& st,
            DirectNativeNextGenState& ng) noexcept
        {
            ID3D12Device* dev = st.directPresentDevice;
            if (!dev || ng.weatherLightningInitFailed)
            {
                return false;
            }
            if (ng.weatherLightningRootSig && ng.weatherLightningPsoRgba16 && ng.weatherLightningPsoR11 &&
                ng.weatherLightningSegUpload[0] && ng.weatherLightningSegUpload[1] && ng.weatherLightningSegUpload[2])
            {
                return true;
            }

            if (!ng.weatherLightningRootSig)
            {
                D3D12_DESCRIPTOR_RANGE depthRange = {};
                depthRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
                depthRange.NumDescriptors = 1u; // t0 = gSceneDepth
                depthRange.BaseShaderRegister = 0u;
                depthRange.RegisterSpace = 0u;
                depthRange.OffsetInDescriptorsFromTableStart = 0u;

                D3D12_ROOT_PARAMETER rootParams[3] = {};
                rootParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
                rootParams[0].Constants.ShaderRegister = 0u;
                rootParams[0].Constants.RegisterSpace = 0u;
                rootParams[0].Constants.Num32BitValues = static_cast<UINT>(sizeof(WeatherLightningRootCbCpu) / 4u);
                rootParams[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                rootParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                rootParams[1].DescriptorTable.NumDescriptorRanges = 1u;
                rootParams[1].DescriptorTable.pDescriptorRanges = &depthRange;
                rootParams[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

                rootParams[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
                rootParams[2].Descriptor.ShaderRegister = 1u; // t1 = gSegments StructuredBuffer
                rootParams[2].Descriptor.RegisterSpace = 0u;
                rootParams[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;

                D3D12_STATIC_SAMPLER_DESC pointSamp = {};
                pointSamp.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
                pointSamp.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                pointSamp.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                pointSamp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                pointSamp.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
                pointSamp.MaxLOD = D3D12_FLOAT32_MAX;
                pointSamp.ShaderRegister = 0u;
                pointSamp.RegisterSpace = 0u;
                pointSamp.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

                D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
                rsDesc.NumParameters = 3u;
                rsDesc.pParameters = rootParams;
                rsDesc.NumStaticSamplers = 1u;
                rsDesc.pStaticSamplers = &pointSamp;
                rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

                ID3DBlob* sigBlob = nullptr;
                ID3DBlob* errBlob = nullptr;
                const HRESULT serHr = D3D12SerializeRootSignature(
                    &rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
                if (errBlob) errBlob->Release();
                if (FAILED(serHr) || !sigBlob)
                {
                    if (sigBlob) sigBlob->Release();
                    ng.weatherLightningInitFailed = true;
                    return false;
                }
                const HRESULT rsHr = dev->CreateRootSignature(
                    0u, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(),
                    __uuidof(ID3D12RootSignature), reinterpret_cast<void**>(&ng.weatherLightningRootSig));
                sigBlob->Release();
                if (FAILED(rsHr) || !ng.weatherLightningRootSig)
                {
                    ng.weatherLightningInitFailed = true;
                    return false;
                }
                (void)ng.weatherLightningRootSig->SetName(L"Firedodo_WeatherLightningRootSig_v1");
            }

            for (U32 i = 0u; i < 3u; ++i)
            {
                if (!ng.weatherLightningSegUpload[i])
                {
                    D3D12_HEAP_PROPERTIES upHeap = {};
                    upHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
                    upHeap.CreationNodeMask = 1u;
                    upHeap.VisibleNodeMask = 1u;
                    D3D12_RESOURCE_DESC bufDesc = {};
                    bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                    bufDesc.Width = static_cast<UINT64>(kMaxLightningSegments) * sizeof(LightningSegmentCpu);
                    bufDesc.Height = 1u;
                    bufDesc.DepthOrArraySize = 1u;
                    bufDesc.MipLevels = 1u;
                    bufDesc.Format = DXGI_FORMAT_UNKNOWN;
                    bufDesc.SampleDesc.Count = 1u;
                    bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                    if (FAILED(dev->CreateCommittedResource(
                            &upHeap, D3D12_HEAP_FLAG_NONE, &bufDesc,
                            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                            IID_PPV_ARGS(&ng.weatherLightningSegUpload[i]))) ||
                        !ng.weatherLightningSegUpload[i])
                    {
                        ng.weatherLightningInitFailed = true;
                        return false;
                    }
                    (void)ng.weatherLightningSegUpload[i]->SetName(L"Firedodo_WeatherLightningSegUpload");
                    const D3D12_RANGE rr{0u, 0u};
                    if (FAILED(ng.weatherLightningSegUpload[i]->Map(0u, &rr, &ng.weatherLightningSegMapped[i])) ||
                        !ng.weatherLightningSegMapped[i])
                    {
                        ng.weatherLightningInitFailed = true;
                        return false;
                    }
                }
            }
            return ensurePassPipelines(ng.weatherLightningInitFailed, [&]() noexcept {
                std::vector<std::uint8_t> vsBytes;
                std::vector<std::uint8_t> psBytes;
                const char* hlsl = firedodoGetNativeWeatherLightningHlsl();
                const bool vs = compileDirectNativeHlslCached("weather_lightning_vs_v2", hlsl, "VSLightningBolt", "vs_5_0", vsBytes);
                const bool ps = compileDirectNativeHlslCached("weather_lightning_ps_v2", hlsl, "PSLightningBolt", "ps_5_0", psBytes);
                if (!vs || !ps)
                {
                    return false;
                }
                D3D12_GRAPHICS_PIPELINE_STATE_DESC desc = {};
                desc.pRootSignature = ng.weatherLightningRootSig;
                desc.VS = {vsBytes.data(), vsBytes.size()};
                desc.PS = {psBytes.data(), psBytes.size()};
                desc.SampleMask = UINT_MAX;
                desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
                desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                desc.RasterizerState.DepthClipEnable = TRUE;

                // Pure additive HDR plasma blend (RGB only so worldHdr.a prim-glow mask stays untouched)
                auto& rt0 = desc.BlendState.RenderTarget[0];
                rt0.BlendEnable = TRUE;
                rt0.SrcBlend = D3D12_BLEND_ONE;
                rt0.DestBlend = D3D12_BLEND_ONE;
                rt0.BlendOp = D3D12_BLEND_OP_ADD;
                rt0.SrcBlendAlpha = D3D12_BLEND_ZERO;
                rt0.DestBlendAlpha = D3D12_BLEND_ONE;
                rt0.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                rt0.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_RED | D3D12_COLOR_WRITE_ENABLE_GREEN | D3D12_COLOR_WRITE_ENABLE_BLUE;

                desc.DepthStencilState.DepthEnable = FALSE;
                desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
                desc.DepthStencilState.StencilEnable = FALSE;

                desc.NumRenderTargets = 1u;
                desc.DSVFormat = DXGI_FORMAT_UNKNOWN;
                desc.SampleDesc.Count = 1u;

                desc.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
                if (!ng.weatherLightningPsoRgba16)
                {
                    (void)firedodoLoadOrCreateGraphicsPso(dev, L"Firedodo_WeatherLightning_RGBA16F_v2", desc, &ng.weatherLightningPsoRgba16);
                }
                desc.RTVFormats[0] = DXGI_FORMAT_R11G11B10_FLOAT;
                if (!ng.weatherLightningPsoR11)
                {
                    (void)firedodoLoadOrCreateGraphicsPso(dev, L"Firedodo_WeatherLightning_R11G11B10F_v2", desc, &ng.weatherLightningPsoR11);
                }
                return ng.weatherLightningPsoRgba16 && ng.weatherLightningPsoR11;
            });
        }

        void syncWeatherShelterUnifiedSrvLocked(
            FiredodoD3D12NativeCutoverState& st,
            DirectNativeNextGenState& ng,
            ID3D12Resource* shelterRes,
            U32 currentFrameSlot) noexcept
        {
            if (!st.directPresentDevice || !st.directPresentSrvMasterHeap || !st.directPresentSrvHeap ||
                st.directPresentSrvDescriptorSize == 0u || !shelterRes)
            {
                return;
            }
            ng.weatherShelterActiveSrvD3D12 = shelterRes;
            const bool masterNeedsUpdate =
                (ng.lastBoundWeatherShelterDepth != shelterRes) ||
                (ng.lastBoundWeatherShelterHeap != st.directPresentSrvMasterHeap);
            if (!masterNeedsUpdate)
            {
                return;
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
            srvDesc.Format = DXGI_FORMAT_R32_FLOAT;
            srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srvDesc.Texture2D.MipLevels = shelterRes->GetDesc().MipLevels; // the merged map has the openness in mip 1

            D3D12_CPU_DESCRIPTOR_HANDLE masterCpu =
                st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
            masterCpu.ptr += static_cast<SIZE_T>(kDirectNativeWeatherShelterSrvSlot) *
                             st.directPresentSrvDescriptorSize;
            st.directPresentDevice->CreateShaderResourceView(
                shelterRes, &srvDesc, masterCpu);
            firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWeatherShelterSrvSlot);

            // Also mirror immediately into the active (retired) frame slot only; never touch in-flight GPU regions.
            const D3D12_CPU_DESCRIPTOR_HANDLE curSlotCpu = unifiedSvCpuHandle(
                st.directPresentSrvHeap,
                st.directPresentSrvDescriptorSize,
                currentFrameSlot % kDirectNativeSrvFrameRegionCount,
                0u,
                kDirectNativeWeatherShelterSrvSlot);
            st.directPresentDevice->CopyDescriptorsSimple(
                1u, curSlotCpu, masterCpu, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

            ng.lastBoundWeatherShelterDepth = shelterRes;
            ng.lastBoundWeatherShelterHeap = st.directPresentSrvMasterHeap;
        }

        bool ensureWeatherShelterMergeLocked(
            FiredodoD3D12NativeCutoverState& st,
            DirectNativeNextGenState& ng) noexcept
        {
            ID3D12Device* dev = st.directPresentDevice;
            if (!dev || ng.weatherShelterMergeInitFailed)
            {
                return false;
            }
            if (ng.weatherShelterMergeRootSig && ng.weatherShelterMergePso && ng.weatherSkyOpennessPso &&
                ng.weatherShelterMergedD3D12[0] && ng.weatherShelterMergedD3D12[1])
            {
                return true;
            }

            D3D12_HEAP_PROPERTIES defHeap = {};
            defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
            defHeap.CreationNodeMask = 1u;
            defHeap.VisibleNodeMask = 1u;

            D3D12_RESOURCE_DESC texDesc = {};
            texDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            texDesc.Width = kShelterDim;
            texDesc.Height = kShelterDim;
            texDesc.DepthOrArraySize = 1u;
            texDesc.MipLevels = static_cast<UINT16>(kSkyOpennessMip + 1u);
            texDesc.Format = DXGI_FORMAT_R32_FLOAT;
            texDesc.SampleDesc.Count = 1u;
            texDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
            texDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

            constexpr D3D12_RESOURCE_STATES kInitState =
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            for (U32 i = 0u; i < 2u; ++i)
            {
                if (!ng.weatherShelterMergedD3D12[i])
                {
                    if (FAILED(dev->CreateCommittedResource(
                            &defHeap, D3D12_HEAP_FLAG_NONE, &texDesc,
                            kInitState, nullptr,
                            IID_PPV_ARGS(&ng.weatherShelterMergedD3D12[i]))) ||
                        !ng.weatherShelterMergedD3D12[i])
                    {
                        ng.weatherShelterMergeInitFailed = true;
                        return false;
                    }
                    (void)ng.weatherShelterMergedD3D12[i]->SetName(
                        (i == 0u) ? L"Firedodo_WeatherShelterMerged0" : L"Firedodo_WeatherShelterMerged1");
                }
            }

            if (!ng.weatherShelterMergeRootSig)
            {
                D3D12_DESCRIPTOR_RANGE srvRange = {};
                srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
                srvRange.NumDescriptors = 2u; // t0 = fresh shelter, t1 = prev merged shelter
                srvRange.BaseShaderRegister = 0u;
                srvRange.RegisterSpace = 0u;
                srvRange.OffsetInDescriptorsFromTableStart = 0u;

                D3D12_DESCRIPTOR_RANGE uavRange = {};
                uavRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
                uavRange.NumDescriptors = 1u; // u0 = curr merged shelter
                uavRange.BaseShaderRegister = 0u;
                uavRange.RegisterSpace = 0u;
                uavRange.OffsetInDescriptorsFromTableStart = 0u;

                D3D12_ROOT_PARAMETER params[3] = {};
                params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
                params[0].Constants.ShaderRegister = 0u;
                params[0].Constants.RegisterSpace = 0u;
                params[0].Constants.Num32BitValues = static_cast<UINT>(sizeof(ShelterMergeConstsCpu) / 4u);
                params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                params[1].DescriptorTable.NumDescriptorRanges = 1u;
                params[1].DescriptorTable.pDescriptorRanges = &srvRange;
                params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                params[2].DescriptorTable.NumDescriptorRanges = 1u;
                params[2].DescriptorTable.pDescriptorRanges = &uavRange;
                params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
                rsDesc.NumParameters = 3u;
                rsDesc.pParameters = params;

                ID3DBlob* sigBlob = nullptr;
                ID3DBlob* errBlob = nullptr;
                const HRESULT serHr = D3D12SerializeRootSignature(
                    &rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
                if (errBlob) errBlob->Release();
                if (FAILED(serHr) || !sigBlob)
                {
                    if (sigBlob) sigBlob->Release();
                    ng.weatherShelterMergeInitFailed = true;
                    return false;
                }
                const HRESULT rsHr = dev->CreateRootSignature(
                    0u, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(),
                    IID_PPV_ARGS(&ng.weatherShelterMergeRootSig));
                sigBlob->Release();
                if (FAILED(rsHr) || !ng.weatherShelterMergeRootSig)
                {
                    ng.weatherShelterMergeInitFailed = true;
                    return false;
                }
                (void)ng.weatherShelterMergeRootSig->SetName(L"Firedodo_WeatherShelterMergeRootSig");
            }

            return ensurePassPipelines(ng.weatherShelterMergeInitFailed, [&]() noexcept {
                const bool merge = compileAndCreateSm50ComputePsoLocked(
                    dev, ng.weatherShelterMergeRootSig, "weather_shelter_merge_cs_v1", firedodoGetNativeWeatherShelterMergeHlsl(),
                    "CSWeatherShelterMerge", ng.weatherShelterMergePso);
                const bool openness = compileAndCreateSm50ComputePsoLocked(
                    dev, ng.weatherShelterMergeRootSig, "weather_sky_openness_cs_v1", firedodoGetNativeWeatherSkyOpennessHlsl(),
                    "CSWeatherSkyOpenness", ng.weatherSkyOpennessPso);
                return merge && openness;
            });
        }

        // The coarse map of roofs further away. Without it there are none more than 32 m away, and all else works.
        bool ensureWeatherRoofsAroundLocked(
            FiredodoD3D12NativeCutoverState& st,
            DirectNativeNextGenState& ng) noexcept
        {
            ID3D12Device* dev = st.directPresentDevice;
            if (!dev || ng.weatherRoofsAroundInitFailed || !ng.weatherShelterMergeRootSig)
            {
                return false;
            }
            if (ng.weatherRoofSquareDepthD3D12 && ng.weatherRoofSquareDsvHeap &&
                ng.weatherRoofsAroundD3D12 && ng.weatherRoofsAroundPso)
            {
                return true;
            }
            if (!ensurePassPipelines(ng.weatherRoofsAroundInitFailed, [&]() noexcept {
                    return compileAndCreateSm50ComputePsoLocked(
                        dev, ng.weatherShelterMergeRootSig, "weather_roofs_around_cs_v1", firedodoGetNativeWeatherShelterMergeHlsl(),
                        "CSWeatherRoofsAround", ng.weatherRoofsAroundPso);
                }))
            {
                return false;
            }
            ng.weatherRoofsAroundInitFailed = true; // until all of it is there

            D3D12_HEAP_PROPERTIES defHeap = {};
            defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
            defHeap.CreationNodeMask = 1u;
            defHeap.VisibleNodeMask = 1u;
            constexpr D3D12_RESOURCE_STATES kInitState =
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

            D3D12_RESOURCE_DESC texDesc = {};
            texDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            texDesc.Width = firedodo_weather::kRoofSquareTexels;
            texDesc.Height = firedodo_weather::kRoofSquareTexels;
            texDesc.DepthOrArraySize = 1u;
            texDesc.MipLevels = 1u;
            texDesc.Format = DXGI_FORMAT_R32_TYPELESS;
            texDesc.SampleDesc.Count = 1u;
            texDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
            texDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
            D3D12_CLEAR_VALUE clearVal = {};
            clearVal.Format = DXGI_FORMAT_D32_FLOAT;
            clearVal.DepthStencil.Depth = 1.0f;
            if (FAILED(dev->CreateCommittedResource(
                    &defHeap, D3D12_HEAP_FLAG_NONE, &texDesc, kInitState, &clearVal,
                    IID_PPV_ARGS(&ng.weatherRoofSquareDepthD3D12))) ||
                !ng.weatherRoofSquareDepthD3D12)
            {
                return false;
            }
            (void)ng.weatherRoofSquareDepthD3D12->SetName(L"Firedodo_WeatherRoofSquareDepth");

            D3D12_DESCRIPTOR_HEAP_DESC dsvHeapDesc = {};
            dsvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
            dsvHeapDesc.NumDescriptors = 1u;
            if (FAILED(dev->CreateDescriptorHeap(&dsvHeapDesc, IID_PPV_ARGS(&ng.weatherRoofSquareDsvHeap))) ||
                !ng.weatherRoofSquareDsvHeap)
            {
                return false;
            }
            (void)ng.weatherRoofSquareDsvHeap->SetName(L"Firedodo_WeatherRoofSquareDsv");
            D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc = {};
            dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
            dsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
            dev->CreateDepthStencilView(
                ng.weatherRoofSquareDepthD3D12, &dsvDesc,
                ng.weatherRoofSquareDsvHeap->GetCPUDescriptorHandleForHeapStart());

            texDesc.Width = firedodo_weather::kRoofsAroundTexels;
            texDesc.Height = firedodo_weather::kRoofsAroundTexels;
            texDesc.Format = DXGI_FORMAT_R32_FLOAT;
            texDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            if (FAILED(dev->CreateCommittedResource(
                    &defHeap, D3D12_HEAP_FLAG_NONE, &texDesc, kInitState, nullptr,
                    IID_PPV_ARGS(&ng.weatherRoofsAroundD3D12))) ||
                !ng.weatherRoofsAroundD3D12)
            {
                return false;
            }
            (void)ng.weatherRoofsAroundD3D12->SetName(L"Firedodo_WeatherRoofsAround");

            ng.weatherRoofsAround.clear();
            ng.weatherRoofsAroundInitFailed = false;
            return true;
        }

        // A picture from straight above of nothing but depth. Both sides of a face count: a roof of prims has only one.
        // ps may be empty.
        D3D12_GRAPHICS_PIPELINE_STATE_DESC depthFromAboveDesc(
            ID3D12RootSignature* rootSig,
            const std::vector<std::uint8_t>& vs,
            const std::vector<std::uint8_t>& ps,
            std::span<const D3D12_INPUT_ELEMENT_DESC> elements) noexcept
        {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC desc = {};
            desc.pRootSignature = rootSig;
            desc.VS = {vs.data(), vs.size()};
            desc.PS = {ps.data(), ps.size()};
            desc.InputLayout = {elements.data(), static_cast<UINT>(elements.size())};
            desc.SampleMask = UINT_MAX;
            desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            desc.RasterizerState.DepthClipEnable = TRUE;
            desc.DepthStencilState.DepthEnable = TRUE;
            desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
            desc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
            desc.NumRenderTargets = 0u;
            desc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            desc.SampleDesc.Count = 1u;
            return desc;
        }

        // The bed of the sea where it is made of things. Without it the waves know only the ground of the region.
        bool ensureSeaBedLocked(
            FiredodoD3D12NativeCutoverState& st,
            DirectNativeNextGenState& ng) noexcept
        {
            ID3D12Device* dev = st.directPresentDevice;
            if (!dev || ng.waterSeaBedInitFailed || !ng.weatherShelterMergeRootSig)
            {
                return false;
            }
            if (ng.waterSeaBedPictureD3D12 && ng.waterSeaBedPictureDsvHeap && ng.waterSeaBedD3D12 && ng.waterSeaLandD3D12 &&
                ng.waterSeaBedThingPso && ng.waterSeaBedSquarePso && ng.waterSeaLandPso)
            {
                return true;
            }
            if (!ng.waterSeaBedThingRootSig)
            {
                D3D12_DESCRIPTOR_RANGE range = {};
                range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
                range.NumDescriptors = 1u;
                D3D12_ROOT_PARAMETER params[2] = {};
                params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
                params[0].Constants.Num32BitValues = 20u;
                params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
                params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                params[1].DescriptorTable = {1u, &range};
                params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
                D3D12_STATIC_SAMPLER_DESC wrap = {};
                wrap.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
                wrap.AddressU = wrap.AddressV = wrap.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
                wrap.MaxLOD = D3D12_FLOAT32_MAX;
                wrap.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
                const D3D12_ROOT_SIGNATURE_DESC desc = {
                    2u, params, 1u, &wrap, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
                if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                        dev, desc, L"Firedodo_SeaBedThingRootSig", ng.waterSeaBedThingRootSig))
                {
                    ng.waterSeaBedInitFailed = true;
                    return false;
                }
            }
            if (!ensurePassPipelines(ng.waterSeaBedInitFailed, [&]() noexcept {
                    const char* const thingHlsl = firedodoGetNativeSeaBedThingHlsl();
                    const D3D12_INPUT_ELEMENT_DESC elements[] = {
                        {"POSITION", 0u, DXGI_FORMAT_R32G32B32_FLOAT, 0u, offsetof(D3D12NativeSceneVertex, position),
                         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
                        {"TEXCOORD", 0u, DXGI_FORMAT_R32G32_FLOAT, 0u, offsetof(D3D12NativeSceneVertex, uv),
                         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
                        {"COLOR", 0u, DXGI_FORMAT_R8G8B8A8_UNORM, 0u, offsetof(D3D12NativeSceneVertex, color),
                         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u}};
                    std::vector<std::uint8_t> vs;
                    std::vector<std::uint8_t> ps;
                    const bool vsMade = compileDirectNativeHlslCached(
                        "sea_bed_thing_vs_v1", thingHlsl, "VSSeaBedThing", "vs_5_0", vs);
                    const bool psMade = compileDirectNativeHlslCached(
                        "sea_bed_thing_ps_v1", thingHlsl, "PSSeaBedThing", "ps_5_0", ps);
                    const bool thing = vsMade && psMade &&
                        SUCCEEDED(firedodoLoadOrCreateGraphicsPso(
                            dev, L"Firedodo_SeaBedThing", depthFromAboveDesc(ng.waterSeaBedThingRootSig, vs, ps, elements),
                            &ng.waterSeaBedThingPso)) &&
                        ng.waterSeaBedThingPso != nullptr;
                    const bool square = compileAndCreateSm50ComputePsoLocked(
                        dev, ng.weatherShelterMergeRootSig, "sea_bed_square_cs_v1", firedodoGetNativeSeaBedSquareHlsl(),
                        "CSSeaBedSquare", ng.waterSeaBedSquarePso);
                    const bool land = compileAndCreateSm50ComputePsoLocked(
                        dev, ng.weatherShelterMergeRootSig, "sea_land_cs_v1", firedodoGetNativeSeaLandHlsl(),
                        "CSSeaLand", ng.waterSeaLandPso);
                    return thing && square && land;
                }))
            {
                return false;
            }
            ng.waterSeaBedInitFailed = true; // until all of it is there

            const auto create = [dev](U32 side, U32 layers, bool isPicture, const wchar_t* name, ID3D12Resource*& out) noexcept
            {
                D3D12_HEAP_PROPERTIES heap = {};
                heap.Type = D3D12_HEAP_TYPE_DEFAULT;
                heap.CreationNodeMask = 1u;
                heap.VisibleNodeMask = 1u;
                D3D12_RESOURCE_DESC desc = {};
                desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
                desc.Width = side;
                desc.Height = side;
                desc.DepthOrArraySize = static_cast<UINT16>(layers);
                desc.MipLevels = 1u;
                desc.Format = isPicture ? DXGI_FORMAT_R32_TYPELESS : DXGI_FORMAT_R32_FLOAT;
                desc.SampleDesc.Count = 1u;
                desc.Flags = isPicture ? D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL : D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
                D3D12_CLEAR_VALUE clear = {};
                clear.Format = DXGI_FORMAT_D32_FLOAT;
                clear.DepthStencil.Depth = 1.0f;
                if (!out)
                {
                    (void)dev->CreateCommittedResource(
                        &heap, D3D12_HEAP_FLAG_NONE, &desc,
                        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                        isPicture ? &clear : nullptr, IID_PPV_ARGS(&out));
                }
                return out != nullptr && SUCCEEDED(out->SetName(name));
            };
            constexpr U32 kPicture = static_cast<U32>(firedodo_weather::kSeaBedPictureM);
            constexpr U32 kThings = static_cast<U32>(firedodo_weather::kSeaBedM);
            constexpr U32 kLand = static_cast<U32>(kSeaLandTexels);
            if (!create(kPicture, 1u, true, L"Firedodo_SeaBedPicture", ng.waterSeaBedPictureD3D12) ||
                !create(kThings, 1u, false, L"Firedodo_SeaBedThings", ng.waterSeaBedD3D12) ||
                !create(kLand, kSeaLandLayers, false, L"Firedodo_SeaLand", ng.waterSeaLandD3D12))
            {
                return false;
            }
            D3D12_DESCRIPTOR_HEAP_DESC dsvHeapDesc = {};
            dsvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
            dsvHeapDesc.NumDescriptors = 1u;
            if (FAILED(dev->CreateDescriptorHeap(&dsvHeapDesc, IID_PPV_ARGS(&ng.waterSeaBedPictureDsvHeap))) ||
                !ng.waterSeaBedPictureDsvHeap)
            {
                return false;
            }
            (void)ng.waterSeaBedPictureDsvHeap->SetName(L"Firedodo_SeaBedPictureDsv");
            D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc = {};
            dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
            dsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
            dev->CreateDepthStencilView(
                ng.waterSeaBedPictureD3D12, &dsvDesc, ng.waterSeaBedPictureDsvHeap->GetCPUDescriptorHandleForHeapStart());

            ng.waterSeaBedAround.clear();
            ng.waterSeaLandMadeOf = {};
            ng.waterSeaBedInitFailed = false;
            return true;
        }

        bool ensureWeatherShelterAudioProbeLocked(
            FiredodoD3D12NativeCutoverState& st,
            DirectNativeNextGenState& ng) noexcept
        {
            ID3D12Device* dev = st.directPresentDevice;
            if (!dev || ng.weatherShelterAudioProbeInitFailed)
            {
                return false;
            }
            if (ng.weatherShelterAudioProbeRootSig &&
                ng.weatherShelterAudioProbePso &&
                ng.weatherShelterAudioStatsD3D12)
            {
                return true;
            }
            if (!ng.weatherShelterAudioStatsD3D12)
            {
                D3D12_HEAP_PROPERTIES defHeap = {};
                defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
                defHeap.CreationNodeMask = 1u;
                defHeap.VisibleNodeMask = 1u;
                D3D12_RESOURCE_DESC bufDesc = {};
                bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                bufDesc.Width = kShelterAudioBufBytes;
                bufDesc.Height = 1u;
                bufDesc.DepthOrArraySize = 1u;
                bufDesc.MipLevels = 1u;
                bufDesc.Format = DXGI_FORMAT_UNKNOWN;
                bufDesc.SampleDesc.Count = 1u;
                bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                bufDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
                if (FAILED(dev->CreateCommittedResource(
                        &defHeap, D3D12_HEAP_FLAG_NONE, &bufDesc,
                        D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr,
                        IID_PPV_ARGS(&ng.weatherShelterAudioStatsD3D12))) ||
                    !ng.weatherShelterAudioStatsD3D12)
                {
                    ng.weatherShelterAudioProbeInitFailed = true;
                    return false;
                }
                (void)ng.weatherShelterAudioStatsD3D12->SetName(L"Firedodo_WeatherShelterAudioStatsUav");
            }
            if (!ng.weatherShelterAudioProbeRootSig)
            {
                D3D12_DESCRIPTOR_RANGE srvRange = {};
                srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
                srvRange.NumDescriptors = 1u;
                srvRange.BaseShaderRegister = 0u;
                srvRange.RegisterSpace = 0u;
                srvRange.OffsetInDescriptorsFromTableStart = 0u;

                D3D12_ROOT_PARAMETER params[3] = {};
                params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
                params[0].Constants.ShaderRegister = 0u;
                params[0].Constants.Num32BitValues = static_cast<UINT>(sizeof(ShelterAudioProbeConstsCpu) / 4u);
                params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                params[1].DescriptorTable.NumDescriptorRanges = 1u;
                params[1].DescriptorTable.pDescriptorRanges = &srvRange;
                params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
                params[2].Descriptor.ShaderRegister = 0u;
                params[2].Descriptor.RegisterSpace = 0u;
                params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
                rsDesc.NumParameters = 3u;
                rsDesc.pParameters = params;

                ID3DBlob* sigBlob = nullptr;
                ID3DBlob* errBlob = nullptr;
                const HRESULT serHr = D3D12SerializeRootSignature(
                    &rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
                if (errBlob) errBlob->Release();
                if (FAILED(serHr) || !sigBlob)
                {
                    if (sigBlob) sigBlob->Release();
                    ng.weatherShelterAudioProbeInitFailed = true;
                    return false;
                }
                const HRESULT rsHr = dev->CreateRootSignature(
                    0u, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(),
                    IID_PPV_ARGS(&ng.weatherShelterAudioProbeRootSig));
                sigBlob->Release();
                if (FAILED(rsHr) || !ng.weatherShelterAudioProbeRootSig)
                {
                    ng.weatherShelterAudioProbeInitFailed = true;
                    return false;
                }
                (void)ng.weatherShelterAudioProbeRootSig->SetName(L"Firedodo_WeatherShelterAudioProbeRootSig");
            }
            return ensurePassPipelines(ng.weatherShelterAudioProbeInitFailed, [&]() noexcept {
                return compileAndCreateSm50ComputePsoLocked(
                    dev, ng.weatherShelterAudioProbeRootSig, "weather_shelter_audio_probe_cs_v1", firedodoGetNativeWeatherShelterAudioProbeHlsl(),
                    "CSWeatherShelterAudioProbe", ng.weatherShelterAudioProbePso);
            });
        }

        inline float wpSrgbToLinear(float c) noexcept
        {
            const float s = std::isfinite(c) ? std::clamp(c, 0.0f, 1.0f) : 0.0f;
            return (s <= 0.04045f) ? (s / 12.92f) : std::pow((s + 0.055f) / 1.055f, 2.4f);
        }

        // The light on what falls or flies in the air (linear): the haze and the sun, or the closed deck of clouds.
        // underDeck: how much more is seen of it there than of something white.
        std::array<float, 3> weatherParticleTint(const DirectNativeWeatherPrecipContext& ctx, float underDeck) noexcept
        {
            constexpr std::array<float, 3> kHaze{0.95f, 1.00f, 1.10f};
            constexpr std::array<float, 3> kSun{0.45f, 0.45f, 0.48f};
            constexpr std::array<float, 3> kLeast{0.015f, 0.018f, 0.024f};
            constexpr std::array<float, 3> kMost{2.2f, 2.2f, 2.4f};
            const std::array<float, 3> deck = firedodo_weather::lightInAir(ctx.weatherDaylight);
            const float closed = std::clamp(ctx.weatherDaylight.closed, 0.0f, 1.0f);
            std::array<float, 3> out{};
            for (std::size_t c = 0u; c < 3u; ++c)
            {
                const float open = wpSrgbToLinear(ctx.eepHorizonHaze[c] * 0.5f) * kHaze[c] +
                    wpSrgbToLinear(ctx.eepSunColor[c]) * kSun[c];
                out[c] = std::clamp(open + (deck[c] * underDeck - open) * closed + kLeast[c], kLeast[c], kMost[c]);
            }
            return out;
        }

        // #16: Sunlit white ocean spray tint matching sea-foam lighting (full sky + sun diffuse in
        // daylight instead of dark translucent rain tint, while still dimming cleanly under overcast/night).
        std::array<float, 3> weatherFoamSprayTint(const DirectNativeWeatherPrecipContext& ctx) noexcept
        {
            constexpr std::array<float, 3> kHaze{0.96f, 1.00f, 1.06f};
            constexpr std::array<float, 3> kSun{0.96f, 0.95f, 0.94f};
            constexpr std::array<float, 3> kLeast{0.022f, 0.026f, 0.032f};
            constexpr std::array<float, 3> kMost{2.8f, 2.8f, 2.9f};
            const std::array<float, 3> deck = firedodo_weather::lightInAir(ctx.weatherDaylight);
            const float closed = std::clamp(ctx.weatherDaylight.closed, 0.0f, 1.0f);
            std::array<float, 3> out{};
            for (std::size_t c = 0u; c < 3u; ++c)
            {
                const float open = wpSrgbToLinear(ctx.eepHorizonHaze[c]) * kHaze[c] +
                    wpSrgbToLinear(ctx.eepSunColor[c]) * kSun[c];
                out[c] = std::clamp(open + (deck[c] * 1.65f - open) * closed + kLeast[c], kLeast[c], kMost[c]);
            }
            return out;
        }

        inline std::array<float, 16> mulOrthoByAffine4x4(
            const std::array<float, 16>& vp,
            const std::array<float, 16>& m) noexcept
        {
            std::array<float, 16> out{};
            for (std::size_t r = 0u; r < 4u; ++r)
            {
                for (std::size_t c = 0u; c < 4u; ++c)
                {
                    out[r * 4u + c] =
                        vp[r * 4u + 0u] * m[0u * 4u + c] +
                        vp[r * 4u + 1u] * m[1u * 4u + c] +
                        vp[r * 4u + 2u] * m[2u * 4u + c] +
                        vp[r * 4u + 3u] * m[3u * 4u + c];
                }
            }
            return out;
        }
    } // namespace

    bool ensureDirectNativeWeatherShelterResourcesLocked(
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        if (!dev || ng.weatherShelterInitFailed)
        {
            return false;
        }
        if (ng.weatherShelterDepthD3D12 && ng.weatherShelterDsvHeap &&
            ng.weatherShelterSrvHeap && ng.weatherShelterRootSig && ng.weatherShelterPso)
        {
            return true;
        }

        if (!ng.weatherShelterDepthD3D12)
        {
            D3D12_HEAP_PROPERTIES defHeap = {};
            defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
            defHeap.CreationNodeMask = 1u;
            defHeap.VisibleNodeMask = 1u;

            D3D12_RESOURCE_DESC texDesc = {};
            texDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            texDesc.Width = kShelterDim;
            texDesc.Height = kShelterDim;
            texDesc.DepthOrArraySize = 1u;
            texDesc.MipLevels = 1u;
            texDesc.Format = DXGI_FORMAT_R32_TYPELESS;
            texDesc.SampleDesc.Count = 1u;
            texDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
            texDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

            D3D12_CLEAR_VALUE clearVal = {};
            clearVal.Format = DXGI_FORMAT_D32_FLOAT;
            clearVal.DepthStencil.Depth = 1.0f;
            clearVal.DepthStencil.Stencil = 0u;

            if (FAILED(dev->CreateCommittedResource(
                    &defHeap, D3D12_HEAP_FLAG_NONE, &texDesc,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                    &clearVal, __uuidof(ID3D12Resource),
                    reinterpret_cast<void**>(&ng.weatherShelterDepthD3D12))) ||
                !ng.weatherShelterDepthD3D12)
            {
                ng.weatherShelterInitFailed = true;
                return false;
            }
            (void)ng.weatherShelterDepthD3D12->SetName(L"Firedodo_WeatherShelterDepth512");
        }

        if (!ng.weatherShelterDsvHeap)
        {
            D3D12_DESCRIPTOR_HEAP_DESC dsvHeapDesc = {};
            dsvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
            dsvHeapDesc.NumDescriptors = 1u;
            dsvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
            if (FAILED(dev->CreateDescriptorHeap(
                    &dsvHeapDesc, __uuidof(ID3D12DescriptorHeap),
                    reinterpret_cast<void**>(&ng.weatherShelterDsvHeap))) ||
                !ng.weatherShelterDsvHeap)
            {
                ng.weatherShelterInitFailed = true;
                return false;
            }
            D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc = {};
            dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
            dsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
            dsvDesc.Texture2D.MipSlice = 0u;
            dev->CreateDepthStencilView(
                ng.weatherShelterDepthD3D12, &dsvDesc,
                ng.weatherShelterDsvHeap->GetCPUDescriptorHandleForHeapStart());
        }

        if (!ng.weatherShelterSrvHeap)
        {
            D3D12_DESCRIPTOR_HEAP_DESC srvHeapDesc = {};
            srvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            srvHeapDesc.NumDescriptors = 1u;
            srvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            if (FAILED(dev->CreateDescriptorHeap(
                    &srvHeapDesc, __uuidof(ID3D12DescriptorHeap),
                    reinterpret_cast<void**>(&ng.weatherShelterSrvHeap))) ||
                !ng.weatherShelterSrvHeap)
            {
                ng.weatherShelterInitFailed = true;
                return false;
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
            srvDesc.Format = DXGI_FORMAT_R32_FLOAT;
            srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srvDesc.Texture2D.MipLevels = 1u;
            dev->CreateShaderResourceView(
                ng.weatherShelterDepthD3D12, &srvDesc,
                ng.weatherShelterSrvHeap->GetCPUDescriptorHandleForHeapStart());
        }

        if (!ng.weatherShelterRootSig)
        {
            D3D12_ROOT_PARAMETER rootParam = {};
            rootParam.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            rootParam.Constants.ShaderRegister = 0u;
            rootParam.Constants.RegisterSpace = 0u;
            rootParam.Constants.Num32BitValues = 16u;
            rootParam.ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;

            D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
            rsDesc.NumParameters = 1u;
            rsDesc.pParameters = &rootParam;
            rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

            ID3DBlob* sigBlob = nullptr;
            ID3DBlob* errBlob = nullptr;
            const HRESULT serHr = D3D12SerializeRootSignature(
                &rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
            if (errBlob) errBlob->Release();
            if (FAILED(serHr) || !sigBlob)
            {
                if (sigBlob) sigBlob->Release();
                ng.weatherShelterInitFailed = true;
                return false;
            }
            const HRESULT rsHr = dev->CreateRootSignature(
                0u, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(),
                __uuidof(ID3D12RootSignature), reinterpret_cast<void**>(&ng.weatherShelterRootSig));
            sigBlob->Release();
            if (FAILED(rsHr) || !ng.weatherShelterRootSig)
            {
                ng.weatherShelterInitFailed = true;
                return false;
            }
            (void)ng.weatherShelterRootSig->SetName(L"Firedodo_WeatherShelterRootSig");
        }

        // Allocate 3-frame ring of tiny 256B readback buffers for zero-stall 16B indoor audio shelter metrics.
        D3D12_HEAP_PROPERTIES rbHeap = {};
        rbHeap.Type = D3D12_HEAP_TYPE_READBACK;
        rbHeap.CreationNodeMask = 1u;
        rbHeap.VisibleNodeMask = 1u;
        D3D12_RESOURCE_DESC rbDesc = {};
        rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rbDesc.Width = kShelterAudioBufBytes;
        rbDesc.Height = 1u;
        rbDesc.DepthOrArraySize = 1u;
        rbDesc.MipLevels = 1u;
        rbDesc.Format = DXGI_FORMAT_UNKNOWN;
        rbDesc.SampleDesc.Count = 1u;
        rbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        for (U32 i = 0u; i < 3u; ++i)
        {
            if (!ng.weatherShelterReadback[i])
            {
                if (SUCCEEDED(dev->CreateCommittedResource(
                        &rbHeap, D3D12_HEAP_FLAG_NONE, &rbDesc,
                        D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                        IID_PPV_ARGS(&ng.weatherShelterReadback[i]))) &&
                    ng.weatherShelterReadback[i])
                {
                    (void)ng.weatherShelterReadback[i]->SetName(L"Firedodo_WeatherShelterAudioReadback");
                    D3D12_RANGE fullRange{0u, kShelterAudioBufBytes};
                    if (FAILED(ng.weatherShelterReadback[i]->Map(0u, &fullRange, &ng.weatherShelterReadbackMapped[i])))
                    {
                        ng.weatherShelterReadbackMapped[i] = nullptr;
                    }
                }
            }
        }
        return ensurePassPipelines(ng.weatherShelterInitFailed, [&]() noexcept {
            std::vector<std::uint8_t> vsBytes;
            const char* hlsl = firedodoGetNativeWeatherShelterHlsl();
            if (!compileDirectNativeHlslCached("weather_shelter_vs_v1", hlsl, "VSShelterDepth", "vs_5_0", vsBytes))
            {
                return false;
            }
            D3D12_INPUT_ELEMENT_DESC posElem = {};
            posElem.SemanticName = "POSITION";
            posElem.SemanticIndex = 0u;
            posElem.Format = DXGI_FORMAT_R32G32B32_FLOAT;
            posElem.InputSlot = 0u;
            posElem.AlignedByteOffset = 0u;
            posElem.InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;

            return SUCCEEDED(firedodoLoadOrCreateGraphicsPso(
                       dev, L"Firedodo_WeatherShelterDepth",
                       depthFromAboveDesc(ng.weatherShelterRootSig, vsBytes, {}, {&posElem, 1u}), &ng.weatherShelterPso)) &&
                ng.weatherShelterPso != nullptr;
        });
    }

    void firedodoGetWeatherAudioShelterMetrics(
        float& outUnderRoof,
        float& outEnclosure,
        float& outRoofDistM) noexcept
    {
        auto& ng = nextGenState();
        if (!ng.weatherShelterValid)
        {
            outUnderRoof = 0.0f;
            outEnclosure = 0.0f;
            outRoofDistM = 32.0f;
            return;
        }
        outUnderRoof = ng.weatherAudioUnderRoof.load(std::memory_order_relaxed);
        outEnclosure = ng.weatherAudioEnclosure.load(std::memory_order_relaxed);
        outRoofDistM = ng.weatherAudioRoofDistM.load(std::memory_order_relaxed);
    }

    namespace
    {
        // Something that stands in the world and can be drawn: not worn, not water and not a particle
        bool standsInTheWorld(
            const DirectNativeWeatherShelterContext& ctx,
            const D3D12NativeMeshDrawItem& draw) noexcept
        {
            if (draw.indexCount < 3u)
            {
                return false;
            }
            const bool isRigged =
                ((draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u) ||
                (draw.riggedAvatarId != 0u) ||
                draw.hasRiggedSortAnchor ||
                ((draw.materialFlags & 128u) != 0u);
            if (isRigged ||
                draw.isAttachment ||
                draw.isWater || draw.pipelineKind == 3u ||
                draw.isWaterExclusion || draw.isParticle ||
                draw.isHudAttachment || draw.hideInMainCameraView)
            {
                return false;
            }

            const std::size_t effStaticMaxIdx = std::max<std::size_t>(
                ctx.staticMaxIdxCount,
                static_cast<std::size_t>(ctx.staticIbv.SizeInBytes / sizeof(U32)));
            const std::size_t effDynamicMaxIdx = std::max<std::size_t>(
                ctx.dynamicMaxIdxCount,
                static_cast<std::size_t>(ctx.dynamicIbv.SizeInBytes / sizeof(U32)));
            const int arena = draw.useStaticArena ? 1 : 0;
            const std::size_t idxEnd =
                static_cast<std::size_t>(draw.firstIndex) + static_cast<std::size_t>(draw.indexCount);
            if (arena == 1)
            {
                if (!ctx.staticBuffersReady || idxEnd > effStaticMaxIdx)
                {
                    return false;
                }
            }
            else
            {
                if (!ctx.dynamicBuffersReady || idxEnd > effDynamicMaxIdx)
                {
                    return false;
                }
            }
            return true;
        }

        // Solid things, and tinted glass that the rain runs off
        bool canBeWeatherRoof(
            const DirectNativeWeatherShelterContext& ctx,
            const D3D12NativeMeshDrawItem& draw) noexcept
        {
            const bool isSolidOpaque = (draw.pipelineKind == 0u);
            const bool isTintedGlassRoof =
                (draw.pipelineKind == 2u) &&
                (draw.blendMode == 0u) &&
                ((draw.materialFlags & kMatFlagUnlitFullbright) == 0u) &&
                (draw.baseColor[3] >= 0.15f && draw.baseColor[3] <= 0.92f);
            return (isSolidOpaque || isTintedGlassRoof) && standsInTheWorld(ctx, draw);
        }

        // setMore: tells the shaders what else they have to know of a thing than where it is
        template <class SetMore>
        void drawFromAbove(
            const DirectNativeWeatherShelterContext& ctx,
            const std::vector<std::size_t>& which,
            const std::array<float, 16>& seenFrom,
            const SetMore& setMore) noexcept
        {
            int boundArena = -1;
            for (const std::size_t di : which)
            {
                const auto& draw = ctx.activeDraws[di];
                const int arena = draw.useStaticArena ? 1 : 0;
                if (boundArena != arena)
                {
                    ctx.cmdList->IASetVertexBuffers(0u, 1u, (arena == 1) ? &ctx.staticVbv : &ctx.dynamicVbv);
                    ctx.cmdList->IASetIndexBuffer((arena == 1) ? &ctx.staticIbv : &ctx.dynamicIbv);
                    boundArena = arena;
                }

                const auto mvp = mulOrthoByAffine4x4(seenFrom, draw.worldMatrixCamRel);
                ctx.cmdList->SetGraphicsRoot32BitConstants(0u, 16u, mvp.data(), 0u);
                setMore(draw);
                ctx.cmdList->DrawIndexedInstanced(
                    draw.indexCount,
                    1u,
                    draw.firstIndex,
                    draw.baseVertex,
                    0u);
                ++ctx.perf.drawIndexedCount;
            }
        }

        void drawWeatherRoofs(
            const DirectNativeWeatherShelterContext& ctx,
            const std::vector<std::size_t>& which,
            const std::array<float, 16>& seenFrom) noexcept
        {
            drawFromAbove(ctx, which, seenFrom, [](const D3D12NativeMeshDrawItem&) noexcept {});
        }

        // One square of the roofs further away, drawn from above and laid into their map (firedodo_weather_roofs.h)
        void recordWeatherRoofSquareLocked(const DirectNativeWeatherShelterContext& ctx) noexcept
        {
            if (!ensureWeatherShelterMergeLocked(ctx.st, ctx.ng) || !ensureWeatherRoofsAroundLocked(ctx.st, ctx.ng) ||
                ctx.st.directPresentSrvHeap == nullptr || ctx.st.directPresentSrvDescriptorSize == 0u)
            {
                return;
            }
            if (ctx.worldTeleported)
            {
                ctx.ng.weatherRoofsAround.clear();
            }
            // The whole map is new every half a second or so. That is enough for houses.
            const firedodo_weather::RoofSquare square = ctx.ng.weatherRoofsAround.due(
                ctx.camOrigin[0], ctx.camOrigin[1], (ctx.frameIndex & 1u) == 0u);
            if (square.slot < 0)
            {
                return;
            }

            constexpr float kHalfM = 0.5f * static_cast<float>(firedodo_weather::kRoofSquareM);
            constexpr U32 kTexels = static_cast<U32>(firedodo_weather::kRoofSquareTexels);
            const std::array<float, 2> corner = square.cornerM();
            const float middleX = corner[0] + kHalfM - ctx.camOrigin[0];
            const float middleY = corner[1] + kHalfM - ctx.camOrigin[1];

            static thread_local std::vector<std::size_t> sSquareDraws;
            sSquareDraws.clear();
            for (std::size_t di = 0u; di < ctx.activeDrawCount; ++di)
            {
                const auto& draw = ctx.activeDraws[di];
                if (!canBeWeatherRoof(ctx, draw))
                {
                    continue;
                }
                const auto& half = draw.worldHalfExtents;
                if (draw.hasLocalCenter && (half[0] + half[1] + half[2]) > 0.001f)
                {
                    // What is less than 1.5 m wide shelters nothing that can be seen from so far away.
                    const auto& m = draw.worldMatrixCamRel;
                    const auto& c = draw.localCenter;
                    const float x = m[0] * c[0] + m[1] * c[1] + m[2] * c[2] + m[3];
                    const float y = m[4] * c[0] + m[5] * c[1] + m[6] * c[2] + m[7];
                    const float z = m[8] * c[0] + m[9] * c[1] + m[10] * c[2] + m[11];
                    if (std::min(half[0], half[1]) < 0.75f ||
                        std::fabs(x - middleX) > kHalfM + half[0] + 16.0f ||
                        std::fabs(y - middleY) > kHalfM + half[1] + 16.0f ||
                        std::fabs(z) > kShelterTopOffsetM + half[2] + 16.0f)
                    {
                        continue;
                    }
                }
                sSquareDraws.push_back(di);
            }
            if (sSquareDraws.empty() && !square.isNew)
            {
                ctx.ng.weatherRoofsAround.drawn(square);
                return;
            }

            constexpr D3D12_RESOURCE_STATES kReadState =
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            const auto change = [&ctx](ID3D12Resource* what, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) noexcept
            {
                D3D12_RESOURCE_BARRIER barrier = {};
                barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                barrier.Transition.pResource = what;
                barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                barrier.Transition.StateBefore = from;
                barrier.Transition.StateAfter = to;
                ctx.cmdList->ResourceBarrier(1u, &barrier);
                ++ctx.perf.resourceBarrierCalls;
                ++ctx.perf.resourceTransitionsCount;
            };

            change(ctx.ng.weatherRoofSquareDepthD3D12, kReadState, D3D12_RESOURCE_STATE_DEPTH_WRITE);
            const D3D12_CPU_DESCRIPTOR_HANDLE dsv = ctx.ng.weatherRoofSquareDsvHeap->GetCPUDescriptorHandleForHeapStart();
            D3D12_VIEWPORT vp = {};
            vp.Width = static_cast<float>(kTexels);
            vp.Height = static_cast<float>(kTexels);
            vp.MaxDepth = 1.0f;
            const D3D12_RECT sc = {0, 0, static_cast<LONG>(kTexels), static_cast<LONG>(kTexels)};
            ctx.cmdList->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0u, 0u, nullptr);
            ctx.cmdList->OMSetRenderTargets(0u, nullptr, FALSE, &dsv);
            ctx.cmdList->RSSetViewports(1u, &vp);
            ctx.cmdList->RSSetScissorRects(1u, &sc);
            ctx.cmdList->SetGraphicsRootSignature(ctx.ng.weatherShelterRootSig);
            ctx.cmdList->SetPipelineState(ctx.ng.weatherShelterPso);
            ctx.cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ++ctx.perf.psoSwitchCount;
            drawWeatherRoofs(
                ctx, sSquareDraws,
                firedodo_weather::seenFromAbove(middleX, middleY, kShelterTopOffsetM, kHalfM, kShelterRangeZM));
            change(ctx.ng.weatherRoofSquareDepthD3D12, D3D12_RESOURCE_STATE_DEPTH_WRITE, kReadState);

            ID3D12Device* dev = ctx.st.directPresentDevice;
            const U32 frameRegion = ctx.frameSlot % kDirectNativeSrvFrameRegionCount;
            const U32 base = kUnifiedPostPassesBase + kUnifiedWeatherShelterMergeOffset;
            D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
            srvDesc.Format = DXGI_FORMAT_R32_FLOAT;
            srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srvDesc.Texture2D.MipLevels = 1u;
            for (U32 at = 6u; at <= 7u; ++at) // the shader reads the first, the table has two
            {
                dev->CreateShaderResourceView(
                    ctx.ng.weatherRoofSquareDepthD3D12, &srvDesc,
                    unifiedSvCpuHandle(ctx.st.directPresentSrvHeap, ctx.st.directPresentSrvDescriptorSize, frameRegion, base, at));
            }
            D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc = {};
            uavDesc.Format = DXGI_FORMAT_R32_FLOAT;
            uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            dev->CreateUnorderedAccessView(
                ctx.ng.weatherRoofsAroundD3D12, nullptr, &uavDesc,
                unifiedSvCpuHandle(ctx.st.directPresentSrvHeap, ctx.st.directPresentSrvDescriptorSize, frameRegion, base, 8u));

            const std::array<int, 2> texel = square.cornerTexel();
            const ShelterMergeConstsCpu consts{
                ctx.mainViewProj,
                {corner[0], corner[1], ctx.camOrigin[2] + kShelterTopOffsetM, 0.0f},
                {ctx.camOrigin[0], ctx.camOrigin[1], ctx.camOrigin[2], kShelterRangeZM},
                {texel[0], texel[1], square.isNew ? 1 : 0, static_cast<S32>(kTexels)}};
            change(ctx.ng.weatherRoofsAroundD3D12, kReadState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            ctx.cmdList->SetComputeRootSignature(ctx.ng.weatherShelterMergeRootSig);
            ctx.cmdList->SetPipelineState(ctx.ng.weatherRoofsAroundPso);
            ctx.cmdList->SetComputeRoot32BitConstants(
                0u, static_cast<UINT>(sizeof(ShelterMergeConstsCpu) / 4u), &consts, 0u);
            ctx.cmdList->SetComputeRootDescriptorTable(
                1u, unifiedSvGpuHandle(ctx.st.directPresentSrvHeap, ctx.st.directPresentSrvDescriptorSize, frameRegion, base, 6u));
            ctx.cmdList->SetComputeRootDescriptorTable(
                2u, unifiedSvGpuHandle(ctx.st.directPresentSrvHeap, ctx.st.directPresentSrvDescriptorSize, frameRegion, base, 8u));
            ctx.cmdList->Dispatch(kTexels / 8u, kTexels / 8u, 1u);
            change(ctx.ng.weatherRoofsAroundD3D12, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, kReadState);
            ctx.ng.weatherRoofsAround.drawn(square);
        }
    }

    ID3D12Resource* recordDirectNativeSeaBedPassLocked(
        const DirectNativeWeatherShelterContext& ctx,
        float waterZ,
        const std::array<SeaLandMap, 2>& ground,
        const std::function<D3D12_GPU_DESCRIPTOR_HANDLE(U32)>& textureOf) noexcept
    {
        using namespace firedodo_weather;
        FiredodoD3D12NativeCutoverState& st = ctx.st;
        DirectNativeNextGenState& ng = ctx.ng;
        if (!ctx.cmdList || !ctx.activeDraws || !ground[0].heights || !ground[1].heights ||
            st.directPresentSrvHeap == nullptr || st.directPresentSrvDescriptorSize == 0u ||
            !ensureWeatherShelterMergeLocked(st, ng) || !ensureSeaBedLocked(st, ng))
        {
            return ng.waterTerrainHeightD3D12;
        }
        if (ctx.worldTeleported)
        {
            ng.waterSeaBedAround.clear();
        }

        // The camera, counted over the whole grid of regions
        const std::array<double, 2> camera = {
            ground[0].cornerGlobal[0] - ground[0].corner[0] + ctx.camOrigin[0],
            ground[0].cornerGlobal[1] - ground[0].corner[1] + ctx.camOrigin[1]};
        const float top = waterZ + kSeaBedTopM;
        const auto cornerFromCamera = [&camera](const std::array<int, 2>& place) noexcept -> std::array<float, 2>
        {
            return {static_cast<float>(static_cast<double>(place[0] * kSeaBedSquareM) - camera[0]),
                    static_cast<float>(static_cast<double>(place[1] * kSeaBedSquareM) - camera[1])};
        };
        const SeaBedSquare square = ng.waterSeaBedAround.due(
            camera[0], camera[1], ctx.frameIndex, [&](const std::array<int, 2>& place) noexcept
            {
                const std::array<float, 2> corner = cornerFromCamera(place);
                return isBoxInPicture(
                    ctx.mainViewProj,
                    {corner[0], corner[1], top - kSeaBedRangeM - ctx.camOrigin[2]},
                    {corner[0] + kSeaBedSquareM, corner[1] + kSeaBedSquareM, top - ctx.camOrigin[2]});
            });
        const std::array<float, 2> corner = cornerFromCamera(square.place);
        constexpr float kHalfM = 0.5f * static_cast<float>(kSeaBedSquareM);
        constexpr float kPictureHalfM = 0.5f * static_cast<float>(kSeaBedPictureM);
        const std::array<float, 2> middle = {corner[0] + kHalfM, corner[1] + kHalfM};

        // Things that lie still, are wide enough, and are neither far under the water nor high above it. A texture that moves
        // makes a thing a moving one. How much they have to hide is told below.
        static thread_local std::vector<std::size_t> sThings;
        sThings.clear();
        for (std::size_t di = 0u; square.slot >= 0 && di < ctx.activeDrawCount; ++di)
        {
            const D3D12NativeMeshDrawItem& draw = ctx.activeDraws[di];
            if (draw.pipelineKind > 2u || !draw.allowPreWaterBodyDepthWrite || draw.isTerrain || draw.isDynamicShadowCaster ||
                !draw.hasLocalCenter || !standsInTheWorld(ctx, draw))
            {
                continue;
            }
            const auto& m = draw.worldMatrixCamRel;
            const auto& c = draw.localCenter;
            const auto& half = draw.worldHalfExtents;
            const auto at = [&m, &c](std::size_t row) noexcept {
                return m[row] * c[0] + m[row + 1u] * c[1] + m[row + 2u] * c[2] + m[row + 3u];
            };
            const float fromWater = at(8u) + ctx.camOrigin[2] - waterZ;
            if (draw.pipelineKind == 2u)
            {
                const float topFromWater = draw.hasWorldZBounds ? (draw.worldMaxZ - waterZ) : (fromWater + half[2]);
                const float botFromWater = draw.hasWorldZBounds ? (draw.worldMinZ - waterZ) : (fromWater - half[2]);
                const float heightSpan = std::max(0.0f, topFromWater - botFromWater);
                const float wideSpan = 2.0f * std::max(half[0], half[1]);
                const bool isFlatOverlay = (heightSpan < 0.25f) || (wideSpan > 12.0f && heightSpan < 0.01f * wideSpan);
                // Flat or fully submerged alpha-blend sheets (turquoise water/coral overlays) must not flatten waves
                // or create straight surf walls; keep alpha-blend beaches that slope up to or sit above the waterline.
                if (topFromWater < -0.10f || (isFlatOverlay && topFromWater < 0.20f))
                {
                    continue;
                }
            }
            if (std::fabs(at(0u) - middle[0]) < kPictureHalfM + half[0] && std::fabs(at(4u) - middle[1]) < kPictureHalfM + half[1] &&
                canStopWaves(half, fromWater))
            {
                sThings.push_back(di);
            }
        }

        constexpr D3D12_RESOURCE_STATES kRead =
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        const auto change = [&ctx](ID3D12Resource* what, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) noexcept
        {
            D3D12_RESOURCE_BARRIER barrier = {};
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition = {what, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, from, to};
            ctx.cmdList->ResourceBarrier(1u, &barrier);
            ++ctx.perf.resourceBarrierCalls;
            ++ctx.perf.resourceTransitionsCount;
        };
        // +0: the picture, +1: things written, +2: things read, +3: the ground, +4: the land. Each table has two to read.
        const U32 base = kUnifiedPostPassesBase + kUnifiedSeaBedOffset;
        const U32 frameRegion = ctx.frameSlot % kDirectNativeSrvFrameRegionCount;
        const auto view = [&](U32 at, ID3D12Resource* what, U32 layers, bool isWritten) noexcept
        {
            const D3D12_CPU_DESCRIPTOR_HANDLE cpu =
                unifiedSvCpuHandle(st.directPresentSrvHeap, st.directPresentSrvDescriptorSize, frameRegion, base, at);
            if (isWritten)
            {
                D3D12_UNORDERED_ACCESS_VIEW_DESC desc = {};
                desc.Format = DXGI_FORMAT_R32_FLOAT;
                desc.ViewDimension = layers > 1u ? D3D12_UAV_DIMENSION_TEXTURE2DARRAY : D3D12_UAV_DIMENSION_TEXTURE2D;
                if (layers > 1u) desc.Texture2DArray.ArraySize = layers;
                st.directPresentDevice->CreateUnorderedAccessView(what, nullptr, &desc, cpu);
                return;
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC desc = {};
            desc.Format = DXGI_FORMAT_R32_FLOAT;
            desc.ViewDimension = layers > 1u ? D3D12_SRV_DIMENSION_TEXTURE2DARRAY : D3D12_SRV_DIMENSION_TEXTURE2D;
            desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            if (layers > 1u) desc.Texture2DArray = {0u, 1u, 0u, layers, 0u, 0.0f};
            else desc.Texture2D.MipLevels = 1u;
            st.directPresentDevice->CreateShaderResourceView(what, &desc, cpu);
        };
        const auto compute = [&](ID3D12PipelineState* pso, const void* constants, std::size_t bytes, U32 read, U32 written) noexcept
        {
            ctx.cmdList->SetComputeRootSignature(ng.weatherShelterMergeRootSig);
            ctx.cmdList->SetPipelineState(pso);
            ctx.cmdList->SetComputeRoot32BitConstants(0u, static_cast<UINT>(bytes / 4u), constants, 0u);
            ctx.cmdList->SetComputeRootDescriptorTable(
                1u, unifiedSvGpuHandle(st.directPresentSrvHeap, st.directPresentSrvDescriptorSize, frameRegion, base, read));
            ctx.cmdList->SetComputeRootDescriptorTable(
                2u, unifiedSvGpuHandle(st.directPresentSrvHeap, st.directPresentSrvDescriptorSize, frameRegion, base, written));
            ++ctx.perf.psoSwitchCount;
        };

        const bool drawsSquare = square.slot >= 0 && (!sThings.empty() || square.holdsThings);
        if (drawsSquare)
        {
            constexpr U32 kTexels = static_cast<U32>(kSeaBedPictureM);
            change(ng.waterSeaBedPictureD3D12, kRead, D3D12_RESOURCE_STATE_DEPTH_WRITE);
            const D3D12_CPU_DESCRIPTOR_HANDLE dsv = ng.waterSeaBedPictureDsvHeap->GetCPUDescriptorHandleForHeapStart();
            const D3D12_VIEWPORT vp = {0.0f, 0.0f, static_cast<float>(kTexels), static_cast<float>(kTexels), 0.0f, 1.0f};
            const D3D12_RECT sc = {0, 0, static_cast<LONG>(kTexels), static_cast<LONG>(kTexels)};
            ctx.cmdList->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0u, 0u, nullptr);
            ctx.cmdList->OMSetRenderTargets(0u, nullptr, FALSE, &dsv);
            ctx.cmdList->RSSetViewports(1u, &vp);
            ctx.cmdList->RSSetScissorRects(1u, &sc);
            ctx.cmdList->SetGraphicsRootSignature(ng.waterSeaBedThingRootSig);
            ctx.cmdList->SetPipelineState(ng.waterSeaBedThingPso);
            ctx.cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ++ctx.perf.psoSwitchCount;
            drawFromAbove(
                ctx, sThings, seenFromAbove(middle[0], middle[1], top - ctx.camOrigin[2], kPictureHalfM, kSeaBedRangeM),
                [&](const D3D12NativeMeshDrawItem& draw)
                {
                    // Under the water a sheer thing counts from where it is in the depth of the picture before the water is
                    // (Pass_PreWaterAlphaBodyDepth), for there a trough below it leaves it bare. Above the water no trough can
                    // do that, and the waves are seen through it: there it counts from where it hides nearly all of them.
                    const bool isSolid = draw.pipelineKind == 0u;
                    const bool isSheer = draw.pipelineKind == 2u;
                    const float least = isSolid ? 0.0f : isSheer ? kFiredodoPreWaterAlphaBodyDepthCutoff : draw.texCoordScaleBias[2];
                    const std::array<float, 4> hidesAndWater = {
                        isSolid ? 1.0f : draw.baseColor[3], least, isSheer ? 0.75f : least, kSeaBedTopM / kSeaBedRangeM};
                    ctx.cmdList->SetGraphicsRoot32BitConstants(0u, 4u, hidesAndWater.data(), 16u);
                    ctx.cmdList->SetGraphicsRootDescriptorTable(1u, textureOf(isSolid ? 2u : draw.textureSlot));
                });
            change(ng.waterSeaBedPictureD3D12, D3D12_RESOURCE_STATE_DEPTH_WRITE, kRead);

            const std::array<int, 2> inMap = square.cornerInMap();
            const SeaBedSquareConstsCpu constants{
                ctx.mainViewProj,
                {corner[0], corner[1], top, ctx.camOrigin[2]},
                {inMap[0], inMap[1], square.holdsThings ? 1 : 0, 0}};
            view(0u, ng.waterSeaBedPictureD3D12, 1u, false);
            view(1u, ng.waterSeaBedD3D12, 1u, true);
            change(ng.waterSeaBedD3D12, kRead, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            compute(ng.waterSeaBedSquarePso, &constants, sizeof(constants), 0u, 1u);
            ctx.cmdList->Dispatch(kSeaBedSquareM / 8, kSeaBedSquareM / 8, 1u);
            change(ng.waterSeaBedD3D12, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, kRead);
        }
        if (square.slot >= 0)
        {
            ng.waterSeaBedAround.drawn(square, ctx.frameIndex, !sThings.empty());
        }

        const U64 holding = ng.waterSeaBedAround.holding(camera[0], camera[1]);
        if (holding == 0u)
        {
            return ng.waterTerrainHeightD3D12;
        }
        const std::array<int, 2> first = SeaBedAround::firstPlace(camera[0], camera[1]);
        const std::array<U64, 5> madeOf = {
            ng.waterTerrainHeightUploadedGen[0], ng.waterTerrainHeightUploadedGen[1], holding,
            static_cast<U64>(first[0]), static_cast<U64>(first[1])};
        if (drawsSquare || madeOf != ng.waterSeaLandMadeOf)
        {
            SeaLandConstsCpu constants{};
            for (std::size_t m = 0u; m < ground.size(); ++m)
            {
                constants.maps[m] = {
                    static_cast<S32>(std::lround(ground[m].cornerGlobal[0])),
                    static_cast<S32>(std::lround(ground[m].cornerGlobal[1])),
                    static_cast<S32>(kSeaLandSpanM[m]) / kSeaLandTexels, 0};
            }
            constants.first = {first[0] * kSeaBedSquareM, first[1] * kSeaBedSquareM};
            constants.holding = {static_cast<U32>(holding), static_cast<U32>(holding >> 32u)};
            constants.waterZ = waterZ;
            view(2u, ng.waterSeaBedD3D12, 1u, false);
            view(3u, ng.waterTerrainHeightD3D12, 2u, false);
            view(4u, ng.waterSeaLandD3D12, kSeaLandLayers, true);
            change(ng.waterSeaLandD3D12, kRead, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            compute(ng.waterSeaLandPso, &constants, sizeof(constants), 2u, 4u);
            ctx.cmdList->Dispatch(kSeaLandTexels / 8, kSeaLandTexels / 8, 2u);
            change(ng.waterSeaLandD3D12, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, kRead);
            ng.waterSeaLandMadeOf = madeOf;
        }
        return ng.waterSeaLandD3D12;
    }

    bool recordDirectNativeWeatherShelterPassLocked(
        const DirectNativeWeatherShelterContext& ctx) noexcept
    {
        if (!ctx.cmdList || !ctx.activeDraws || ctx.activeDrawCount == 0u)
        {
            return false;
        }
        if (!ensureDirectNativeWeatherShelterResourcesLocked(ctx.st, ctx.ng))
        {
            return false;
        }
        ID3D12Resource* const currentActiveShelter =
            ctx.ng.weatherShelterActiveSrvD3D12 ? ctx.ng.weatherShelterActiveSrvD3D12 : ctx.ng.weatherShelterDepthD3D12;
        syncWeatherShelterUnifiedSrvLocked(ctx.st, ctx.ng, currentActiveShelter, ctx.frameSlot);
        recordWeatherRoofSquareLocked(ctx);

        // Texel-snapped 64x64m anchor (0.125m texel grid) to prevent swimming shelter edges while moving.
        const float snapX = std::floor(ctx.camOrigin[0] * 8.0f) * 0.125f;
        const float snapY = std::floor(ctx.camOrigin[1] * 8.0f) * 0.125f;
        const float snapZ = std::floor(ctx.camOrigin[2] * 2.0f) * 0.5f;

        const float dx = snapX - ctx.ng.weatherShelterAnchorWorld[0];
        const float dy = snapY - ctx.ng.weatherShelterAnchorWorld[1];
        const float dz = snapZ - ctx.ng.weatherShelterAnchorWorld[2];
        const bool movedEnough = (dx * dx + dy * dy >= 0.25f) || (std::fabs(dz) >= 1.0f);
        const bool periodicDue = (ctx.frameIndex - ctx.ng.weatherShelterLastUpdateFrame >= 4u);

        if (ctx.ng.weatherShelterValid && !ctx.worldTeleported && !movedEnough && !periodicDue)
        {
            harvestShelterAudioReadbackSlot(ctx.ng, ctx.frameSlot % 3u);
            return true;
        }

        const float topZ = snapZ + kShelterTopOffsetM;
        const float offX = snapX - ctx.camOrigin[0];
        const float offY = snapY - ctx.camOrigin[1];
        const float topCamRelZ = topZ - ctx.camOrigin[2];
        const float invRangeZ = 1.0f / kShelterRangeZM;

        // Pre-filter eligible shelter draws before clearing gShelterDepth so transient zoom/LOD/cull frames
        // with zero solid draws NEVER wipe a valid shelter depth map (preventing 3D snow vanish on zoom).
        static thread_local std::vector<std::size_t> sShelterDrawIndices;
        sShelterDrawIndices.clear();
        sShelterDrawIndices.reserve(std::min<std::size_t>(ctx.activeDrawCount, 2048u));
        for (std::size_t di = 0u; di < ctx.activeDrawCount; ++di)
        {
            const auto& draw = ctx.activeDraws[di];
            if (!canBeWeatherRoof(ctx, draw))
            {
                continue;
            }

            const auto& m = draw.worldMatrixCamRel;
            // Generous coarse AABB cull against the 64x64x192m top-down shelter box (+24m XY / +16m Z safety
            // margin so large off-center road/plaza mesh slabs are never falsely dropped while zooming).
            const float hx = draw.worldHalfExtents[0];
            const float hy = draw.worldHalfExtents[1];
            const float hz = draw.worldHalfExtents[2];
            if (!draw.isTerrain && draw.hasLocalCenter && (hx + hy + hz) > 0.001f)
            {
                const float lx = draw.localCenter[0];
                const float ly = draw.localCenter[1];
                const float lz = draw.localCenter[2];
                const float dcx = m[0] * lx + m[1] * ly + m[2] * lz + m[3];
                const float dcy = m[4] * lx + m[5] * ly + m[6] * lz + m[7];
                const float dcz = m[8] * lx + m[9] * ly + m[10] * lz + m[11];
                if (std::fabs(dcx - offX) > (kShelterHalfSpanM + hx + 24.0f) ||
                    std::fabs(dcy - offY) > (kShelterHalfSpanM + hy + 24.0f) ||
                    (dcz + hz) < (topCamRelZ - kShelterRangeZM - 16.0f) ||
                    (dcz - hz) > (topCamRelZ + 16.0f))
                {
                    continue;
                }
            }
            sShelterDrawIndices.push_back(di);
        }

        if (sShelterDrawIndices.empty() && ctx.ng.weatherShelterValid && !ctx.worldTeleported)
        {
            harvestShelterAudioReadbackSlot(ctx.ng, ctx.frameSlot % 3u);
            return true;
        }

        const std::array<float, 16> orthoTopDown =
            firedodo_weather::seenFromAbove(offX, offY, topCamRelZ, kShelterHalfSpanM, kShelterRangeZM);

        constexpr D3D12_RESOURCE_STATES kShelterSrvState =
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

        D3D12_RESOURCE_BARRIER toWrite = {};
        toWrite.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        toWrite.Transition.pResource = ctx.ng.weatherShelterDepthD3D12;
        toWrite.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        toWrite.Transition.StateBefore = kShelterSrvState;
        toWrite.Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
        ctx.cmdList->ResourceBarrier(1u, &toWrite);
        ++ctx.perf.resourceBarrierCalls;
        ++ctx.perf.resourceTransitionsCount;

        const D3D12_CPU_DESCRIPTOR_HANDLE shelterDsv =
            ctx.ng.weatherShelterDsvHeap->GetCPUDescriptorHandleForHeapStart();
        D3D12_VIEWPORT vp = {};
        vp.Width = static_cast<float>(kShelterDim);
        vp.Height = static_cast<float>(kShelterDim);
        vp.MinDepth = 0.0f;
        vp.MaxDepth = 1.0f;
        const D3D12_RECT sc = {0, 0, static_cast<LONG>(kShelterDim), static_cast<LONG>(kShelterDim)};

        ctx.cmdList->ClearDepthStencilView(shelterDsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0u, 0u, nullptr);
        ctx.cmdList->OMSetRenderTargets(0u, nullptr, FALSE, &shelterDsv);
        ctx.cmdList->RSSetViewports(1u, &vp);
        ctx.cmdList->RSSetScissorRects(1u, &sc);
        ctx.cmdList->SetGraphicsRootSignature(ctx.ng.weatherShelterRootSig);
        ctx.cmdList->SetPipelineState(ctx.ng.weatherShelterPso);
        ctx.cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ++ctx.perf.psoSwitchCount;

        drawWeatherRoofs(ctx, sShelterDrawIndices, orthoTopDown);

        // Transition fresh shelter depth map back to SRV before temporal merge, audio probe, or opaque/precip sampling.
        D3D12_RESOURCE_BARRIER toSrv = {};
        toSrv.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        toSrv.Transition.pResource = ctx.ng.weatherShelterDepthD3D12;
        toSrv.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        toSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
        toSrv.Transition.StateAfter = kShelterSrvState;
        ctx.cmdList->ResourceBarrier(1u, &toSrv);
        ++ctx.perf.resourceBarrierCalls;
        ++ctx.perf.resourceTransitionsCount;

        // Frustum-aware temporal shelter retention merge: retains off-frustum roofs & behind-camera ground
        // via exact integer texel reprojection so looking down indoors or zooming never punches holes
        // in roof shelter or 3D snow blankets, while evicting deleted/moved objects that are in view.
        ID3D12Resource* activeShelterRes = ctx.ng.weatherShelterDepthD3D12;
        if (ctx.st.directPresentDevice != nullptr &&
            ctx.st.directPresentSrvHeap != nullptr &&
            ctx.st.directPresentSrvDescriptorSize != 0u &&
            ensureWeatherShelterMergeLocked(ctx.st, ctx.ng))
        {
            ID3D12Device* dev = ctx.st.directPresentDevice;
            const U32 slot = ctx.frameSlot % kDirectNativeSrvFrameRegionCount;
            const U32 writeIdx = ctx.ng.weatherShelterMergeWriteIdx & 1u;
            const U32 readIdx = 1u - writeIdx;

            bool resetPrev = !ctx.ng.weatherShelterMergeValid || ctx.worldTeleported;
            S32 shiftTexX = 0;
            S32 shiftTexY = 0;
            float deltaTopZOverRange = 0.0f;
            if (!resetPrev)
            {
                shiftTexX = static_cast<S32>(std::llround((snapX - ctx.ng.weatherShelterPrevAnchorWorld[0]) * 8.0f));
                shiftTexY = -static_cast<S32>(std::llround((snapY - ctx.ng.weatherShelterPrevAnchorWorld[1]) * 8.0f));
                const float deltaZ = snapZ - ctx.ng.weatherShelterPrevAnchorWorld[2];
                deltaTopZOverRange = deltaZ * invRangeZ;
                if (std::abs(shiftTexX) >= static_cast<S32>(kShelterDim) ||
                    std::abs(shiftTexY) >= static_cast<S32>(kShelterDim) ||
                    std::fabs(deltaZ) >= kShelterRangeZM * 0.75f)
                {
                    resetPrev = true;
                    shiftTexX = 0;
                    shiftTexY = 0;
                    deltaTopZOverRange = 0.0f;
                }
            }

            const U32 mergeBase = kUnifiedPostPassesBase + kUnifiedWeatherShelterMergeOffset;
            auto mergeCpuAt = [&](U32 localOff) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
                return unifiedSvCpuHandle(
                    ctx.st.directPresentSrvHeap, ctx.st.directPresentSrvDescriptorSize,
                    slot, mergeBase, localOff);
            };
            auto mergeGpuAt = [&](U32 localOff) noexcept -> D3D12_GPU_DESCRIPTOR_HANDLE {
                return unifiedSvGpuHandle(
                    ctx.st.directPresentSrvHeap, ctx.st.directPresentSrvDescriptorSize,
                    slot, mergeBase, localOff);
            };

            D3D12_SHADER_RESOURCE_VIEW_DESC shSrvDesc = {};
            shSrvDesc.Format = DXGI_FORMAT_R32_FLOAT;
            shSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            shSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            shSrvDesc.Texture2D.MipLevels = 1u;
            dev->CreateShaderResourceView(ctx.ng.weatherShelterDepthD3D12, &shSrvDesc, mergeCpuAt(0u));
            dev->CreateShaderResourceView(ctx.ng.weatherShelterMergedD3D12[readIdx], &shSrvDesc, mergeCpuAt(1u));

            D3D12_UNORDERED_ACCESS_VIEW_DESC mergeUavDesc = {};
            mergeUavDesc.Format = DXGI_FORMAT_R32_FLOAT;
            mergeUavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            dev->CreateUnorderedAccessView(ctx.ng.weatherShelterMergedD3D12[writeIdx], nullptr, &mergeUavDesc, mergeCpuAt(2u));
            const bool roofsAroundKnown = ctx.ng.weatherRoofsAroundD3D12 != nullptr && ctx.ng.weatherRoofsAround.complete();
            dev->CreateShaderResourceView(ctx.ng.weatherShelterMergedD3D12[writeIdx], &shSrvDesc, mergeCpuAt(3u));
            dev->CreateShaderResourceView(
                roofsAroundKnown ? ctx.ng.weatherRoofsAroundD3D12 : ctx.ng.weatherShelterMergedD3D12[writeIdx],
                &shSrvDesc, mergeCpuAt(4u));
            mergeUavDesc.Texture2D.MipSlice = kSkyOpennessMip;
            dev->CreateUnorderedAccessView(ctx.ng.weatherShelterMergedD3D12[writeIdx], nullptr, &mergeUavDesc, mergeCpuAt(5u));

            D3D12_RESOURCE_BARRIER mergeToUav = {};
            mergeToUav.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            mergeToUav.Transition.pResource = ctx.ng.weatherShelterMergedD3D12[writeIdx];
            mergeToUav.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            mergeToUav.Transition.StateBefore = kShelterSrvState;
            mergeToUav.Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            ctx.cmdList->ResourceBarrier(1u, &mergeToUav);

            const ShelterMergeConstsCpu mergeConsts{
                ctx.mainViewProj,
                {snapX, snapY, topZ, deltaTopZOverRange},
                {ctx.camOrigin[0], ctx.camOrigin[1], ctx.camOrigin[2], kShelterRangeZM},
                {shiftTexX, shiftTexY, resetPrev ? 1 : 0, static_cast<S32>(kShelterDim)}};

            ctx.cmdList->SetComputeRootSignature(ctx.ng.weatherShelterMergeRootSig);
            ctx.cmdList->SetPipelineState(ctx.ng.weatherShelterMergePso);
            ctx.cmdList->SetComputeRoot32BitConstants(
                0u, static_cast<UINT>(sizeof(ShelterMergeConstsCpu) / 4u), &mergeConsts, 0u);
            ctx.cmdList->SetComputeRootDescriptorTable(1u, mergeGpuAt(0u));
            ctx.cmdList->SetComputeRootDescriptorTable(2u, mergeGpuAt(2u));
            ctx.cmdList->Dispatch((kShelterDim + 7u) / 8u, (kShelterDim + 7u) / 8u, 1u);

            D3D12_RESOURCE_BARRIER mergeToSrv = mergeToUav;
            mergeToSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            mergeToSrv.Transition.StateAfter = kShelterSrvState;
            mergeToSrv.Transition.Subresource = 0u;
            ctx.cmdList->ResourceBarrier(1u, &mergeToSrv);
            ctx.ng.weatherSkyOpennessValid = (ctx.ng.weatherSkyOpennessPso != nullptr);
            if (ctx.ng.weatherSkyOpennessValid)
            {
                // From the finished roofs to how much of the sky is seen below them. The constants are the same but for
                // one (z of uShiftAndFlags).
                ctx.cmdList->SetPipelineState(ctx.ng.weatherSkyOpennessPso);
                ctx.cmdList->SetComputeRoot32BitConstant(
                    0u, roofsAroundKnown ? 1u : 0u,
                    static_cast<UINT>(offsetof(ShelterMergeConstsCpu, shiftAndFlags) / 4u + 2u));
                ctx.cmdList->SetComputeRootDescriptorTable(1u, mergeGpuAt(3u));
                ctx.cmdList->SetComputeRootDescriptorTable(2u, mergeGpuAt(5u));
                constexpr U32 kGroups = kShelterDim / 4u / 8u;
                ctx.cmdList->Dispatch(kGroups, kGroups, 1u);
            }
            mergeToSrv.Transition.Subresource = kSkyOpennessMip;
            ctx.cmdList->ResourceBarrier(1u, &mergeToSrv);
            ctx.perf.resourceBarrierCalls += 3u;
            ctx.perf.resourceTransitionsCount += 3u;

            activeShelterRes = ctx.ng.weatherShelterMergedD3D12[writeIdx];
            ctx.ng.weatherShelterMergeWriteIdx = 1u - writeIdx;
            ctx.ng.weatherShelterMergeValid = true;
            ctx.ng.weatherShelterPrevAnchorWorld = {snapX, snapY, snapZ};
        }
        else
        {
            ctx.ng.weatherSkyOpennessValid = false;
        }
        syncWeatherShelterUnifiedSrvLocked(ctx.st, ctx.ng, activeShelterRes, ctx.frameSlot);

        // Harvest the retired readback slot from 3 frames ago (guaranteed GPU-complete -> 0.00 ms stall!)
        const U32 rbSlot = ctx.frameSlot % 3u;
        harvestShelterAudioReadbackSlot(ctx.ng, rbSlot);

        // Run a 1-thread compute shader over the SRV shelter map and copy 16B stats to READBACK
        // (100% D3D12-legal: zero depth-stencil CopyTextureRegion sub-box violations).
        if (ctx.ng.weatherShelterReadback[rbSlot] != nullptr &&
            ctx.st.directPresentSrvHeap != nullptr &&
            ctx.st.directPresentSrvDescriptorSize != 0u &&
            ensureWeatherShelterAudioProbeLocked(ctx.st, ctx.ng))
        {
            const float invTexel = static_cast<float>(kShelterDim) / (2.0f * kShelterHalfSpanM);
            const S32 camTexX = std::clamp(
                static_cast<S32>(std::floor((ctx.camOrigin[0] - snapX) * invTexel)) + static_cast<S32>(kShelterDim / 2u),
                0,
                static_cast<S32>(kShelterDim - 1u));
            const S32 camTexY = std::clamp(
                static_cast<S32>(std::floor((snapY - ctx.camOrigin[1]) * invTexel)) + static_cast<S32>(kShelterDim / 2u),
                0,
                static_cast<S32>(kShelterDim - 1u));

            const ShelterAudioProbeConstsCpu probeConsts{
                camTexX, camTexY, static_cast<S32>(kShelterDim), 0,
                ctx.camOrigin[2], topZ, kShelterRangeZM, 0.0f};
            const D3D12_GPU_DESCRIPTOR_HANDLE shelterSrvGpu = unifiedSvGpuHandle(
                ctx.st.directPresentSrvHeap,
                ctx.st.directPresentSrvDescriptorSize,
                ctx.frameSlot % kDirectNativeSrvFrameRegionCount,
                0u,
                kDirectNativeWeatherShelterSrvSlot);

            ctx.cmdList->SetComputeRootSignature(ctx.ng.weatherShelterAudioProbeRootSig);
            ctx.cmdList->SetPipelineState(ctx.ng.weatherShelterAudioProbePso);
            ctx.cmdList->SetComputeRoot32BitConstants(
                0u, static_cast<UINT>(sizeof(ShelterAudioProbeConstsCpu) / 4u), &probeConsts, 0u);
            ctx.cmdList->SetComputeRootDescriptorTable(1u, shelterSrvGpu);
            ctx.cmdList->SetComputeRootUnorderedAccessView(
                2u, ctx.ng.weatherShelterAudioStatsD3D12->GetGPUVirtualAddress());
            ctx.cmdList->Dispatch(1u, 1u, 1u);

            D3D12_RESOURCE_BARRIER statsToCopy = {};
            statsToCopy.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            statsToCopy.Transition.pResource = ctx.ng.weatherShelterAudioStatsD3D12;
            statsToCopy.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            statsToCopy.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            statsToCopy.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
            ctx.cmdList->ResourceBarrier(1u, &statsToCopy);

            ctx.cmdList->CopyBufferRegion(
                ctx.ng.weatherShelterReadback[rbSlot], 0u,
                ctx.ng.weatherShelterAudioStatsD3D12, 0u, 16u);
            ctx.ng.weatherShelterReadbackValid[rbSlot] = true;

            D3D12_RESOURCE_BARRIER statsToUav = statsToCopy;
            statsToUav.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
            statsToUav.Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            ctx.cmdList->ResourceBarrier(1u, &statsToUav);
            ctx.perf.resourceBarrierCalls += 2u;
            ctx.perf.resourceTransitionsCount += 2u;
        }

        ctx.ng.weatherShelterAnchorWorld = {snapX, snapY, snapZ};
        ctx.ng.weatherShelterLastUpdateFrame = ctx.frameIndex;
        ctx.ng.weatherShelterValid = true;
        return true;
    }

    bool ensureDirectNativeWeatherPrecipPipelinesLocked(
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        if (!dev || ng.weatherPrecipInitFailed)
        {
            return false;
        }
        if (ng.weatherPrecipRootSig && ng.weatherPrecipPsoStdZ && ng.weatherPrecipPsoRevZ)
        {
            return true;
        }

        if (!ng.weatherPrecipRootSig)
        {
            D3D12_DESCRIPTOR_RANGE srvRange = {};
            srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            srvRange.NumDescriptors = 3u; // t0 = gShelterDepth, t1 = gSceneDepth, t2 = gSnowAtlas
            srvRange.BaseShaderRegister = 0u;
            srvRange.RegisterSpace = 0u;
            srvRange.OffsetInDescriptorsFromTableStart = 0u;

            D3D12_ROOT_PARAMETER rootParams[2] = {};
            rootParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            rootParams[0].Constants.ShaderRegister = 0u;
            rootParams[0].Constants.RegisterSpace = 0u;
            rootParams[0].Constants.Num32BitValues = static_cast<UINT>(sizeof(WeatherPrecipRootCbCpu) / 4u);
            rootParams[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            rootParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            rootParams[1].DescriptorTable.NumDescriptorRanges = 1u;
            rootParams[1].DescriptorTable.pDescriptorRanges = &srvRange;
            rootParams[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_STATIC_SAMPLER_DESC staticSamps[2] = {};
            staticSamps[0].Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
            staticSamps[0].AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            staticSamps[0].AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            staticSamps[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            staticSamps[0].ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
            staticSamps[0].MaxLOD = D3D12_FLOAT32_MAX;
            staticSamps[0].ShaderRegister = 0u;
            staticSamps[0].RegisterSpace = 0u;
            staticSamps[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            // s1: Trilinear clamp with MaxLOD = 7.0 (2x2 mip = 1 texel per quadrant) -> zero cross-tile atlas bleed!
            staticSamps[1].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
            staticSamps[1].AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            staticSamps[1].AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            staticSamps[1].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            staticSamps[1].ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
            staticSamps[1].MinLOD = 0.0f;
            staticSamps[1].MaxLOD = 7.0f;
            staticSamps[1].ShaderRegister = 1u;
            staticSamps[1].RegisterSpace = 0u;
            staticSamps[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
            rsDesc.NumParameters = 2u;
            rsDesc.pParameters = rootParams;
            rsDesc.NumStaticSamplers = 2u;
            rsDesc.pStaticSamplers = staticSamps;
            rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

            ID3DBlob* sigBlob = nullptr;
            ID3DBlob* errBlob = nullptr;
            const HRESULT serHr = D3D12SerializeRootSignature(
                &rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
            if (errBlob) errBlob->Release();
            if (FAILED(serHr) || !sigBlob)
            {
                if (sigBlob) sigBlob->Release();
                ng.weatherPrecipInitFailed = true;
                return false;
            }
            const HRESULT rsHr = dev->CreateRootSignature(
                0u, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(),
                __uuidof(ID3D12RootSignature), reinterpret_cast<void**>(&ng.weatherPrecipRootSig));
            sigBlob->Release();
            if (FAILED(rsHr) || !ng.weatherPrecipRootSig)
            {
                ng.weatherPrecipInitFailed = true;
                return false;
            }
            (void)ng.weatherPrecipRootSig->SetName(L"Firedodo_WeatherPrecipRootSig_v4");
        }

        return ensurePassPipelines(ng.weatherPrecipInitFailed, [&]() noexcept {
            std::vector<std::uint8_t> vsBytes;
            std::vector<std::uint8_t> psBytes;
            const char* hlsl = firedodoGetNativeWeatherPrecipHlsl();
            const bool vs = compileDirectNativeHlslCached("weather_precip_vs_v8", hlsl, "VSWeatherPrecip", "vs_5_0", vsBytes);
            const bool ps = compileDirectNativeHlslCached("weather_precip_ps_v5", hlsl, "PSWeatherPrecip", "ps_5_0", psBytes);
            if (!vs || !ps)
            {
                return false;
            }
            D3D12_GRAPHICS_PIPELINE_STATE_DESC desc = {};
            desc.pRootSignature = ng.weatherPrecipRootSig;
            desc.VS = {vsBytes.data(), vsBytes.size()};
            desc.PS = {psBytes.data(), psBytes.size()};
            desc.SampleMask = UINT_MAX;
            desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            desc.RasterizerState.DepthClipEnable = TRUE;

            desc.BlendState.AlphaToCoverageEnable = FALSE;
            desc.BlendState.IndependentBlendEnable = FALSE;
            auto& rt0 = desc.BlendState.RenderTarget[0];
            rt0.BlendEnable = TRUE;
            rt0.SrcBlend = D3D12_BLEND_SRC_ALPHA;
            rt0.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
            rt0.BlendOp = D3D12_BLEND_OP_ADD;
            rt0.SrcBlendAlpha = D3D12_BLEND_ZERO;
            rt0.DestBlendAlpha = D3D12_BLEND_ONE;
            rt0.BlendOpAlpha = D3D12_BLEND_OP_ADD;
            rt0.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

            // Software depth occlusion against gSceneDepth in PSWeatherPrecip handles both
            // native (R16G16B16A16_FLOAT) and DLSS/TAA upscaled (R11G11B10_FLOAT) HDR targets.
            desc.DepthStencilState.DepthEnable = FALSE;
            desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
            desc.DepthStencilState.StencilEnable = FALSE;

            desc.NumRenderTargets = 1u;
            desc.DSVFormat = DXGI_FORMAT_UNKNOWN;
            desc.SampleDesc.Count = 1u;

            desc.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
            if (!ng.weatherPrecipPsoStdZ)
            {
                (void)firedodoLoadOrCreateGraphicsPso(dev, L"Firedodo_WeatherPrecipPostDlss_RGBA16F_v8", desc, &ng.weatherPrecipPsoStdZ);
            }
            desc.RTVFormats[0] = DXGI_FORMAT_R11G11B10_FLOAT;
            if (!ng.weatherPrecipPsoRevZ)
            {
                (void)firedodoLoadOrCreateGraphicsPso(dev, L"Firedodo_WeatherPrecipPostDlss_R11G11B10F_v8", desc, &ng.weatherPrecipPsoRevZ);
            }
            return ng.weatherPrecipPsoStdZ && ng.weatherPrecipPsoRevZ;
        });
    }

    namespace
    {
        struct alignas(16) WeatherAtmoFxCbCpu
        {
            std::array<float, 16> viewProj{};
            std::array<float, 4> camOriginAndTime{};
            std::array<float, 4> windAndRain{};
            std::array<float, 4> tintAndSnow{};
            std::array<float, 4> shelterParams{};
            std::array<float, 4> frontOriginAndDir{};
            std::array<float, 4> frontStateAndWater{};
            std::array<float, 4> viewportInvAndRevZ{};
            std::array<float, 4> counts{};
            std::array<float, 4> spindriftDrift{};
            std::array<float, 4> thermalFxParams{};
            std::array<std::array<float, 4>, kDirectNativeMaxWeatherBreathEmitters> breathPosAndRate{};
            std::array<std::array<float, 4>, kDirectNativeMaxWeatherBreathEmitters> breathDirAndPhase{};
        };
        static_assert(sizeof(WeatherAtmoFxCbCpu) <= 512u, "WeatherAtmoFxCbCpu must fit in 512B CB slot");

        struct WeatherBreathMailbox
        {
            std::mutex mtx;
            std::array<WeatherBreathEmitterCpu32, kDirectNativeMaxWeatherBreathEmitters> emitters{};
            U32 count = 0u;
        };
        WeatherBreathMailbox gWeatherBreathMailbox{};

        struct WeatherAtmoFxGpuState
        {
            ID3D12RootSignature* rootSig = nullptr;
            ID3D12PipelineState* psoRgba16 = nullptr;
            ID3D12PipelineState* psoR11 = nullptr;
            ID3D12Resource* cbUpload[3]{nullptr, nullptr, nullptr};
            void* cbMapped[3]{nullptr, nullptr, nullptr};
            bool initFailed = false;
        };
        WeatherAtmoFxGpuState gWeatherAtmoFxGpu{};

        struct alignas(16) IndoorDustCbCpu
        {
            std::array<float, 16> viewProj{};
            std::array<float, 4> camOriginAndTime{};
            std::array<float, 4> sunDirAndVis{};
            std::array<float, 4> shelterParams{};
            std::array<float, 4> viewportAndFlags{};
            std::array<float, 4> dustParams{};
            std::array<std::array<float, 4>, 3> airLightRows{};
        };
        static_assert(sizeof(IndoorDustCbCpu) <= 512u, "IndoorDustCbCpu must fit in 512B CB slot");

        struct IndoorDustGpuState
        {
            ID3D12RootSignature* rootSig = nullptr;
            ID3D12PipelineState* psoRgba16 = nullptr;
            ID3D12PipelineState* psoR11 = nullptr;
            ID3D12Resource* cbUpload[3] = {nullptr, nullptr, nullptr};
            void* cbMapped[3] = {nullptr, nullptr, nullptr};
            bool initFailed = false;
        };
        IndoorDustGpuState gIndoorDustGpu{};

        bool ensureDirectNativeIndoorDustPipelinesLocked(
            FiredodoD3D12NativeCutoverState& st) noexcept
        {
            ID3D12Device* dev = st.directPresentDevice;
            if (!dev || gIndoorDustGpu.initFailed)
            {
                return false;
            }
            if (gIndoorDustGpu.rootSig && gIndoorDustGpu.psoRgba16 && gIndoorDustGpu.psoR11 &&
                gIndoorDustGpu.cbUpload[0] && gIndoorDustGpu.cbMapped[0])
            {
                return true;
            }
            if (!gIndoorDustGpu.rootSig)
            {
                D3D12_DESCRIPTOR_RANGE srvRange = {};
                srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
                srvRange.NumDescriptors = 4u; // t0=shelter2D, t1=sceneDepth2D, t2=volFogFroxel3D, t3=airLight3D
                srvRange.BaseShaderRegister = 0u;
                srvRange.RegisterSpace = 0u;
                srvRange.OffsetInDescriptorsFromTableStart = 0u;

                D3D12_ROOT_PARAMETER rootParams[2] = {};
                rootParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
                rootParams[0].Descriptor.ShaderRegister = 0u;
                rootParams[0].Descriptor.RegisterSpace = 0u;
                rootParams[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                rootParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                rootParams[1].DescriptorTable.NumDescriptorRanges = 1u;
                rootParams[1].DescriptorTable.pDescriptorRanges = &srvRange;
                rootParams[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                D3D12_STATIC_SAMPLER_DESC staticSamps[2] = {};
                staticSamps[0].Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
                staticSamps[0].AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                staticSamps[0].AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                staticSamps[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                staticSamps[0].ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
                staticSamps[0].MaxLOD = D3D12_FLOAT32_MAX;
                staticSamps[0].ShaderRegister = 0u;
                staticSamps[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                staticSamps[1] = staticSamps[0];
                staticSamps[1].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
                staticSamps[1].ShaderRegister = 1u;

                D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
                rsDesc.NumParameters = 2u;
                rsDesc.pParameters = rootParams;
                rsDesc.NumStaticSamplers = 2u;
                rsDesc.pStaticSamplers = staticSamps;
                rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

                ID3DBlob* sigBlob = nullptr;
                ID3DBlob* errBlob = nullptr;
                const HRESULT serHr = D3D12SerializeRootSignature(
                    &rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
                if (errBlob) errBlob->Release();
                if (FAILED(serHr) || !sigBlob)
                {
                    if (sigBlob) sigBlob->Release();
                    gIndoorDustGpu.initFailed = true;
                    return false;
                }
                const HRESULT rsHr = dev->CreateRootSignature(
                    0u, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(),
                    __uuidof(ID3D12RootSignature), reinterpret_cast<void**>(&gIndoorDustGpu.rootSig));
                sigBlob->Release();
                if (FAILED(rsHr) || !gIndoorDustGpu.rootSig)
                {
                    gIndoorDustGpu.initFailed = true;
                    return false;
                }
                (void)gIndoorDustGpu.rootSig->SetName(L"Firedodo_IndoorDustRootSig_v1");
            }

            D3D12_HEAP_PROPERTIES upHeap = {};
            upHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
            D3D12_RESOURCE_DESC cbDesc = {};
            cbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            cbDesc.Width = 512u;
            cbDesc.Height = 1u;
            cbDesc.DepthOrArraySize = 1u;
            cbDesc.MipLevels = 1u;
            cbDesc.SampleDesc.Count = 1u;
            cbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

            for (U32 i = 0u; i < 3u; ++i)
            {
                if (!gIndoorDustGpu.cbUpload[i])
                {
                    if (FAILED(dev->CreateCommittedResource(
                            &upHeap, D3D12_HEAP_FLAG_NONE, &cbDesc,
                            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                            __uuidof(ID3D12Resource), reinterpret_cast<void**>(&gIndoorDustGpu.cbUpload[i]))) ||
                        !gIndoorDustGpu.cbUpload[i])
                    {
                        gIndoorDustGpu.initFailed = true;
                        return false;
                    }
                    D3D12_RANGE noRead{0u, 0u};
                    if (FAILED(gIndoorDustGpu.cbUpload[i]->Map(0u, &noRead, &gIndoorDustGpu.cbMapped[i])) ||
                        !gIndoorDustGpu.cbMapped[i])
                    {
                        gIndoorDustGpu.initFailed = true;
                        return false;
                    }
                }
            }
            return ensurePassPipelines(gIndoorDustGpu.initFailed, [&]() noexcept {
                std::vector<std::uint8_t> vsBytes;
                std::vector<std::uint8_t> psBytes;
                const char* hlsl = firedodoGetNativeIndoorDustHlsl();
                const bool vs = compileDirectNativeHlslCached("indoor_dust_vs_v3", hlsl, "VSIndoorDust", "vs_5_0", vsBytes);
                const bool ps = compileDirectNativeHlslCached("indoor_dust_ps_v3", hlsl, "PSIndoorDust", "ps_5_0", psBytes);
                if (!vs || !ps)
                {
                    return false;
                }
                D3D12_GRAPHICS_PIPELINE_STATE_DESC desc = {};
                desc.pRootSignature = gIndoorDustGpu.rootSig;
                desc.VS = {vsBytes.data(), vsBytes.size()};
                desc.PS = {psBytes.data(), psBytes.size()};
                desc.SampleMask = UINT_MAX;
                desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
                desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                desc.RasterizerState.DepthClipEnable = TRUE;

                auto& rt0 = desc.BlendState.RenderTarget[0];
                rt0.BlendEnable = TRUE;
                rt0.SrcBlend = D3D12_BLEND_SRC_ALPHA;
                rt0.DestBlend = D3D12_BLEND_ONE;
                rt0.BlendOp = D3D12_BLEND_OP_ADD;
                rt0.SrcBlendAlpha = D3D12_BLEND_ZERO;
                rt0.DestBlendAlpha = D3D12_BLEND_ONE;
                rt0.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                rt0.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_RED | D3D12_COLOR_WRITE_ENABLE_GREEN | D3D12_COLOR_WRITE_ENABLE_BLUE;

                desc.DepthStencilState.DepthEnable = FALSE;
                desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
                desc.DepthStencilState.StencilEnable = FALSE;

                desc.NumRenderTargets = 1u;
                desc.DSVFormat = DXGI_FORMAT_UNKNOWN;
                desc.SampleDesc.Count = 1u;

                desc.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
                if (!gIndoorDustGpu.psoRgba16)
                {
                    (void)firedodoLoadOrCreateGraphicsPso(dev, L"Firedodo_IndoorDustPostDlss_RGBA16F_v3", desc, &gIndoorDustGpu.psoRgba16);
                }
                desc.RTVFormats[0] = DXGI_FORMAT_R11G11B10_FLOAT;
                if (!gIndoorDustGpu.psoR11)
                {
                    (void)firedodoLoadOrCreateGraphicsPso(dev, L"Firedodo_IndoorDustPostDlss_R11G11B10F_v3", desc, &gIndoorDustGpu.psoR11);
                }
                return gIndoorDustGpu.psoRgba16 && gIndoorDustGpu.psoR11;
            });
        }

        bool ensureDirectNativeWeatherAtmoFxPipelinesLocked(
            FiredodoD3D12NativeCutoverState& st) noexcept
        {
            ID3D12Device* dev = st.directPresentDevice;
            if (!dev || gWeatherAtmoFxGpu.initFailed)
            {
                return false;
            }
            if (gWeatherAtmoFxGpu.rootSig && gWeatherAtmoFxGpu.psoRgba16 && gWeatherAtmoFxGpu.psoR11 &&
                gWeatherAtmoFxGpu.cbUpload[0] && gWeatherAtmoFxGpu.cbMapped[0])
            {
                return true;
            }

            if (!gWeatherAtmoFxGpu.rootSig)
            {
                D3D12_DESCRIPTOR_RANGE srvRange = {};
                srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
                srvRange.NumDescriptors = 2u; // t0 = gShelterDepth, t1 = gSceneDepth
                srvRange.BaseShaderRegister = 0u;
                srvRange.RegisterSpace = 0u;
                srvRange.OffsetInDescriptorsFromTableStart = 0u;

                D3D12_ROOT_PARAMETER rootParams[2] = {};
                rootParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
                rootParams[0].Descriptor.ShaderRegister = 0u;
                rootParams[0].Descriptor.RegisterSpace = 0u;
                rootParams[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                rootParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                rootParams[1].DescriptorTable.NumDescriptorRanges = 1u;
                rootParams[1].DescriptorTable.pDescriptorRanges = &srvRange;
                rootParams[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                D3D12_STATIC_SAMPLER_DESC staticSamp = {};
                staticSamp.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
                staticSamp.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                staticSamp.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                staticSamp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                staticSamp.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
                staticSamp.MaxLOD = D3D12_FLOAT32_MAX;
                staticSamp.ShaderRegister = 0u;
                staticSamp.RegisterSpace = 0u;
                staticSamp.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
                rsDesc.NumParameters = 2u;
                rsDesc.pParameters = rootParams;
                rsDesc.NumStaticSamplers = 1u;
                rsDesc.pStaticSamplers = &staticSamp;
                rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

                ID3DBlob* sigBlob = nullptr;
                ID3DBlob* errBlob = nullptr;
                const HRESULT serHr = D3D12SerializeRootSignature(
                    &rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
                if (errBlob) errBlob->Release();
                if (FAILED(serHr) || !sigBlob)
                {
                    if (sigBlob) sigBlob->Release();
                    gWeatherAtmoFxGpu.initFailed = true;
                    return false;
                }
                const HRESULT rsHr = dev->CreateRootSignature(
                    0u, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(),
                    __uuidof(ID3D12RootSignature), reinterpret_cast<void**>(&gWeatherAtmoFxGpu.rootSig));
                sigBlob->Release();
                if (FAILED(rsHr) || !gWeatherAtmoFxGpu.rootSig)
                {
                    gWeatherAtmoFxGpu.initFailed = true;
                    return false;
                }
                (void)gWeatherAtmoFxGpu.rootSig->SetName(L"Firedodo_WeatherAtmoFxRootSig_v1");
            }

            D3D12_HEAP_PROPERTIES upHeap = {};
            upHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
            D3D12_RESOURCE_DESC cbDesc = {};
            cbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            cbDesc.Width = 512u;
            cbDesc.Height = 1u;
            cbDesc.DepthOrArraySize = 1u;
            cbDesc.MipLevels = 1u;
            cbDesc.SampleDesc.Count = 1u;
            cbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

            for (U32 i = 0u; i < 3u; ++i)
            {
                if (!gWeatherAtmoFxGpu.cbUpload[i])
                {
                    if (FAILED(dev->CreateCommittedResource(
                            &upHeap, D3D12_HEAP_FLAG_NONE, &cbDesc,
                            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                            __uuidof(ID3D12Resource), reinterpret_cast<void**>(&gWeatherAtmoFxGpu.cbUpload[i]))) ||
                        !gWeatherAtmoFxGpu.cbUpload[i])
                    {
                        gWeatherAtmoFxGpu.initFailed = true;
                        return false;
                    }
                    D3D12_RANGE noRead{0u, 0u};
                    if (FAILED(gWeatherAtmoFxGpu.cbUpload[i]->Map(0u, &noRead, &gWeatherAtmoFxGpu.cbMapped[i])) ||
                        !gWeatherAtmoFxGpu.cbMapped[i])
                    {
                        gWeatherAtmoFxGpu.initFailed = true;
                        return false;
                    }
                }
            }
            return ensurePassPipelines(gWeatherAtmoFxGpu.initFailed, [&]() noexcept {
                std::vector<std::uint8_t> vsBytes;
                std::vector<std::uint8_t> psBytes;
                const char* hlsl = firedodoGetNativeWeatherAtmoFxHlsl();
                const bool vs = compileDirectNativeHlslCached("weather_atmo_fx_vs_v4", hlsl, "VSWeatherAtmoFx", "vs_5_0", vsBytes);
                const bool ps = compileDirectNativeHlslCached("weather_atmo_fx_ps_v4", hlsl, "PSWeatherAtmoFx", "ps_5_0", psBytes);
                if (!vs || !ps)
                {
                    return false;
                }
                D3D12_GRAPHICS_PIPELINE_STATE_DESC desc = {};
                desc.pRootSignature = gWeatherAtmoFxGpu.rootSig;
                desc.VS = {vsBytes.data(), vsBytes.size()};
                desc.PS = {psBytes.data(), psBytes.size()};
                desc.SampleMask = UINT_MAX;
                desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
                desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                desc.RasterizerState.DepthClipEnable = TRUE;

                auto& rt0 = desc.BlendState.RenderTarget[0];
                rt0.BlendEnable = TRUE;
                rt0.SrcBlend = D3D12_BLEND_SRC_ALPHA;
                rt0.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
                rt0.BlendOp = D3D12_BLEND_OP_ADD;
                rt0.SrcBlendAlpha = D3D12_BLEND_ZERO;
                rt0.DestBlendAlpha = D3D12_BLEND_ONE;
                rt0.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                rt0.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

                desc.DepthStencilState.DepthEnable = FALSE;
                desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
                desc.DepthStencilState.StencilEnable = FALSE;

                desc.NumRenderTargets = 1u;
                desc.DSVFormat = DXGI_FORMAT_UNKNOWN;
                desc.SampleDesc.Count = 1u;

                desc.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
                if (!gWeatherAtmoFxGpu.psoRgba16)
                {
                    (void)firedodoLoadOrCreateGraphicsPso(dev, L"Firedodo_WeatherAtmoFxPostDlss_RGBA16F_v2", desc, &gWeatherAtmoFxGpu.psoRgba16);
                }
                desc.RTVFormats[0] = DXGI_FORMAT_R11G11B10_FLOAT;
                if (!gWeatherAtmoFxGpu.psoR11)
                {
                    (void)firedodoLoadOrCreateGraphicsPso(dev, L"Firedodo_WeatherAtmoFxPostDlss_R11G11B10F_v2", desc, &gWeatherAtmoFxGpu.psoR11);
                }
                return gWeatherAtmoFxGpu.psoRgba16 && gWeatherAtmoFxGpu.psoR11;
            });
        }
    } // namespace

    void firedodoPublishWeatherBreathEmitters(
        const WeatherBreathEmitterCpu32* emitters,
        U32 emitterCount) noexcept
    {
        const U32 clamped = std::min(emitterCount, kDirectNativeMaxWeatherBreathEmitters);
        std::lock_guard<std::mutex> lk(gWeatherBreathMailbox.mtx);
        gWeatherBreathMailbox.count = clamped;
        if (emitters && clamped > 0u)
        {
            std::memcpy(
                gWeatherBreathMailbox.emitters.data(),
                emitters,
                static_cast<std::size_t>(clamped) * sizeof(WeatherBreathEmitterCpu32));
        }
    }

    void releaseDirectNativeWeatherPrecipAuxResourcesLocked() noexcept
    {
        if (gWeatherAtmoFxGpu.psoRgba16) { gWeatherAtmoFxGpu.psoRgba16->Release(); gWeatherAtmoFxGpu.psoRgba16 = nullptr; }
        if (gWeatherAtmoFxGpu.psoR11) { gWeatherAtmoFxGpu.psoR11->Release(); gWeatherAtmoFxGpu.psoR11 = nullptr; }
        if (gWeatherAtmoFxGpu.rootSig) { gWeatherAtmoFxGpu.rootSig->Release(); gWeatherAtmoFxGpu.rootSig = nullptr; }
        for (U32 i = 0u; i < 3u; ++i)
        {
            if (gWeatherAtmoFxGpu.cbUpload[i])
            {
                if (gWeatherAtmoFxGpu.cbMapped[i])
                {
                    gWeatherAtmoFxGpu.cbUpload[i]->Unmap(0u, nullptr);
                    gWeatherAtmoFxGpu.cbMapped[i] = nullptr;
                }
                gWeatherAtmoFxGpu.cbUpload[i]->Release();
                gWeatherAtmoFxGpu.cbUpload[i] = nullptr;
            }
        }
        gWeatherAtmoFxGpu.initFailed = false;
        if (gIndoorDustGpu.psoRgba16) { gIndoorDustGpu.psoRgba16->Release(); gIndoorDustGpu.psoRgba16 = nullptr; }
        if (gIndoorDustGpu.psoR11) { gIndoorDustGpu.psoR11->Release(); gIndoorDustGpu.psoR11 = nullptr; }
        if (gIndoorDustGpu.rootSig) { gIndoorDustGpu.rootSig->Release(); gIndoorDustGpu.rootSig = nullptr; }
        for (U32 i = 0u; i < 3u; ++i)
        {
            if (gIndoorDustGpu.cbUpload[i])
            {
                if (gIndoorDustGpu.cbMapped[i])
                {
                    gIndoorDustGpu.cbUpload[i]->Unmap(0u, nullptr);
                    gIndoorDustGpu.cbMapped[i] = nullptr;
                }
                gIndoorDustGpu.cbUpload[i]->Release();
                gIndoorDustGpu.cbUpload[i] = nullptr;
            }
        }
        gIndoorDustGpu.initFailed = false;
    }

    bool recordDirectNativeWeatherPrecipPassLocked(
        const DirectNativeWeatherPrecipContext& ctx) noexcept
    {
        if (ctx.weatherSnap.lightningComing())
        {
            // A bolt is over in 0.7 s: what draws it is made before it strikes.
            (void)ensureDirectNativeWeatherLightningPipelinesLocked(ctx.st, ctx.ng);
        }
        const bool wantPrecip = ctx.weatherSnap.hasPrecipitation();
        const bool wantLightning = ctx.weatherSnap.hasActiveLightningBolt();
        const bool wantAtmoFx = ctx.weatherSnap.hasAtmoFx();
        const bool wantSpray = ctx.ng.waterSprayThisFrame;
        const bool wantIndoorDust =
            ctx.indoorDustEnabled &&
            (ctx.indoorDustIntensity > 1e-3f) &&
            ctx.ng.volFogHistoryValid &&
            (ctx.ng.volFogHistoryD3D12[ctx.ng.volFogHistoryPingPongIdx % 2u] != nullptr);
        if (!ctx.cmdList || (!wantPrecip && !wantLightning && !wantAtmoFx && !wantSpray && !wantIndoorDust) ||
            !ctx.sceneDepthRes || ctx.targetWidth == 0u || ctx.targetHeight == 0u ||
            !ctx.st.directPresentDevice || !ctx.st.directPresentSrvHeap ||
            ctx.st.directPresentSrvDescriptorSize == 0u)
        {
            return false;
        }

        bool canDrawPrecip = false;
        ID3D12PipelineState* precipPso = nullptr;
        U32 rainCount = 0u;
        U32 snowCount = 0u;
        U32 hailCount = 0u;
        U32 totalCount = 0u;
        if (wantPrecip && ensureDirectNativeWeatherPrecipPipelinesLocked(ctx.st, ctx.ng))
        {
            precipPso = (ctx.targetRtvFormat == DXGI_FORMAT_R11G11B10_FLOAT)
                ? ctx.ng.weatherPrecipPsoRevZ
                : ctx.ng.weatherPrecipPsoStdZ;
            const float rainIntensity = std::clamp(ctx.weatherSnap.rainIntensity, 0.0f, 1.0f);
            const float snowIntensity = std::clamp(ctx.weatherSnap.snowIntensity, 0.0f, 1.0f);
            const float hailIntensity = std::clamp(ctx.weatherSnap.hailIntensity, 0.0f, 1.0f);
            // Allow user Precip Strength > 1.0 to boost particle density even in full Thunderstorm / Blizzard / Hail.
            const float densityBoost = std::clamp(ctx.weatherSnap.precipDensityScale, 1.0f, 2.0f);
            rainCount = (rainIntensity > 1e-3f)
                ? std::clamp(static_cast<U32>((1200.0f + rainIntensity * 14800.0f) * densityBoost), 256u, 24000u)
                : 0u;
            snowCount = (snowIntensity > 1e-3f)
                ? std::clamp(static_cast<U32>((1200.0f + snowIntensity * 16800.0f) * densityBoost), 256u, 26000u)
                : 0u;
            hailCount = (hailIntensity > 1e-3f)
                ? std::clamp(static_cast<U32>((1000.0f + hailIntensity * 11000.0f) * densityBoost), 256u, 20000u)
                : 0u;
            totalCount = rainCount + snowCount + hailCount;
            canDrawPrecip = (precipPso != nullptr && ctx.ng.weatherPrecipRootSig != nullptr && totalCount > 0u);
        }

        bool canDrawLightning = false;
        ID3D12PipelineState* lightningPso = nullptr;
        if (wantLightning && ensureDirectNativeWeatherLightningPipelinesLocked(ctx.st, ctx.ng))
        {
            lightningPso = (ctx.targetRtvFormat == DXGI_FORMAT_R11G11B10_FLOAT)
                ? ctx.ng.weatherLightningPsoR11
                : ctx.ng.weatherLightningPsoRgba16;
            if (ctx.ng.weatherLightningCachedBoltId != ctx.weatherSnap.lightningBoltId)
            {
                buildProceduralLightningSegments(
                    ctx.weatherSnap.lightningBoltId,
                    ctx.weatherSnap.lightningStartWorld,
                    ctx.weatherSnap.lightningEndWorld,
                    ctx.weatherSnap.lightningIsCloudToGround,
                    ctx.ng.weatherLightningCachedSegData,
                    ctx.ng.weatherLightningCachedSegCount);
                ctx.ng.weatherLightningCachedBoltId = ctx.weatherSnap.lightningBoltId;
            }
            const U32 slotIdx = ctx.frameSlot % 3u;
            if (lightningPso && ctx.ng.weatherLightningRootSig &&
                ctx.ng.weatherLightningCachedSegCount > 0u &&
                ctx.ng.weatherLightningSegMapped[slotIdx] != nullptr)
            {
                std::memcpy(
                    ctx.ng.weatherLightningSegMapped[slotIdx],
                    ctx.ng.weatherLightningCachedSegData.data(),
                    static_cast<std::size_t>(ctx.ng.weatherLightningCachedSegCount) * sizeof(LightningSegmentCpu));
                canDrawLightning = true;
            }
        }

        bool canDrawAtmoFx = false;
        ID3D12PipelineState* atmoFxPso = nullptr;
        U32 atmoSplashCount = 0u;
        U32 atmoDripCount = 0u;
        U32 atmoSpindriftCount = 0u;
        U32 atmoBreathPuffCount = 0u;
        U32 atmoThermalCount = 0u;
        std::array<WeatherBreathEmitterCpu32, kDirectNativeMaxWeatherBreathEmitters> localBreathEmitters{};
        U32 localBreathEmitterCount = 0u;
        if (wantAtmoFx && ensureDirectNativeWeatherAtmoFxPipelinesLocked(ctx.st))
        {
            atmoFxPso = (ctx.targetRtvFormat == DXGI_FORMAT_R11G11B10_FLOAT)
                ? gWeatherAtmoFxGpu.psoR11
                : gWeatherAtmoFxGpu.psoRgba16;
            const bool shelterReady =
                ctx.weatherSnap.shelterOcclusionEnabled &&
                ctx.ng.weatherShelterValid &&
                ctx.ng.weatherShelterDepthD3D12 != nullptr;
            if (ctx.weatherSnap.hasRainSplashesOrDrips())
            {
                const float rInt = std::max(
                    std::clamp(ctx.weatherSnap.rainIntensity, 0.0f, 1.0f),
                    std::clamp(ctx.weatherSnap.hailIntensity, 0.0f, 1.0f) * 0.90f);
                if (rInt > 0.08f)
                {
                    atmoSplashCount = std::clamp(static_cast<U32>(160.0f + rInt * 608.0f), 96u, 768u);
                }
                if (shelterReady && (rInt > 0.06f || ctx.weatherSnap.wetness > 0.35f))
                {
                    atmoDripCount = 441u; // 21x21 world-locked meter grid for roof-eave overhang probes
                }
            }
            if (shelterReady && ctx.weatherSnap.hasSnowSpindrift())
            {
                const float wSpd = std::sqrt(
                    ctx.weatherSnap.windXY[0] * ctx.weatherSnap.windXY[0] +
                    ctx.weatherSnap.windXY[1] * ctx.weatherSnap.windXY[1]);
                const float spinFactor = std::clamp(
                    std::max(ctx.weatherSnap.snowIntensity, ctx.weatherSnap.snowCover) * (wSpd / 10.0f),
                    0.25f, 1.0f);
                atmoSpindriftCount = std::clamp(static_cast<U32>(80.0f + spinFactor * 176.0f), 64u, 256u);
            }
            if (ctx.weatherSnap.hasColdBreath())
            {
                std::lock_guard<std::mutex> lk(gWeatherBreathMailbox.mtx);
                localBreathEmitterCount = std::min(gWeatherBreathMailbox.count, kDirectNativeMaxWeatherBreathEmitters);
                if (localBreathEmitterCount > 0u)
                {
                    std::memcpy(
                        localBreathEmitters.data(),
                        gWeatherBreathMailbox.emitters.data(),
                        static_cast<std::size_t>(localBreathEmitterCount) * sizeof(WeatherBreathEmitterCpu32));
                }
                atmoBreathPuffCount = localBreathEmitterCount * 6u;
            }
            if (shelterReady && ctx.weatherSnap.hasHeatSteam())
            {
                atmoThermalCount = std::clamp(
                    static_cast<U32>(56.0f + ctx.weatherSnap.heatSteamIntensity * 120.0f),
                    48u, 176u);
            }
            else if (ctx.weatherSnap.hasDiamondDust())
            {
                atmoThermalCount = std::clamp(
                    static_cast<U32>(96.0f + ctx.weatherSnap.diamondDustIntensity * 192.0f),
                    80u, 288u);
            }
            const U32 atmoTotal = atmoSplashCount + atmoDripCount + atmoSpindriftCount + atmoBreathPuffCount + atmoThermalCount;
            const U32 slotIdx = ctx.frameSlot % 3u;
            canDrawAtmoFx =
                (atmoFxPso != nullptr && gWeatherAtmoFxGpu.rootSig != nullptr &&
                 gWeatherAtmoFxGpu.cbUpload[slotIdx] != nullptr && gWeatherAtmoFxGpu.cbMapped[slotIdx] != nullptr &&
                 atmoTotal > 0u);
        }

        bool canDrawIndoorDust = false;
        ID3D12PipelineState* indoorDustPso = nullptr;
        U32 indoorDustMoteCount = 0u;
        if (wantIndoorDust && ensureDirectNativeIndoorDustPipelinesLocked(ctx.st))
        {
            indoorDustPso = (ctx.targetRtvFormat == DXGI_FORMAT_R11G11B10_FLOAT)
                ? gIndoorDustGpu.psoR11
                : gIndoorDustGpu.psoRgba16;
            const float dustStr = std::clamp(ctx.indoorDustIntensity, 0.0f, 2.0f);
            indoorDustMoteCount = std::clamp(
                static_cast<U32>(880.0f + dustStr * 1160.0f), 512u, 3200u);
            const U32 slotIdx = ctx.frameSlot % 3u;
            canDrawIndoorDust =
                (indoorDustPso != nullptr && gIndoorDustGpu.rootSig != nullptr &&
                 gIndoorDustGpu.cbUpload[slotIdx] != nullptr && gIndoorDustGpu.cbMapped[slotIdx] != nullptr &&
                 indoorDustMoteCount > 0u);
        }

        const bool canDrawSpray = wantSpray && prepareDirectNativeWaterSprayLocked(ctx.st, ctx.ng);
        if (!canDrawPrecip && !canDrawLightning && !canDrawAtmoFx && !canDrawSpray && !canDrawIndoorDust)
        {
            return false;
        }

        const bool useShelter =
            (canDrawPrecip || canDrawAtmoFx || canDrawSpray) &&
            ctx.weatherSnap.shelterOcclusionEnabled &&
            ctx.ng.weatherShelterValid &&
            ctx.ng.weatherShelterDepthD3D12 != nullptr;

        ID3D12Resource* const shelterTex = useShelter
            ? (ctx.ng.weatherShelterActiveSrvD3D12 ? ctx.ng.weatherShelterActiveSrvD3D12 : ctx.ng.weatherShelterDepthD3D12)
            : nullptr;

        ID3D12Resource* snowAtlasTex = nullptr;
        if (canDrawPrecip)
        {
            const bool snowAtlasReady = ensureAndUploadWeatherSnowAtlasLocked(ctx.st, ctx.ng, ctx.cmdList, ctx.perf);
            snowAtlasTex = snowAtlasReady ? ctx.ng.weatherSnowAtlasD3D12 : nullptr;
        }

        const D3D12_CPU_DESCRIPTOR_HANDLE srv0Cpu = unifiedSvCpuHandle(
            ctx.st.directPresentSrvHeap,
            ctx.st.directPresentSrvDescriptorSize,
            ctx.frameSlot,
            kUnifiedPostPassesBase + kUnifiedWeatherPrecipOffset,
            0u);
        const D3D12_CPU_DESCRIPTOR_HANDLE srv1Cpu = unifiedSvCpuHandle(
            ctx.st.directPresentSrvHeap,
            ctx.st.directPresentSrvDescriptorSize,
            ctx.frameSlot,
            kUnifiedPostPassesBase + kUnifiedWeatherPrecipOffset,
            1u);
        const D3D12_CPU_DESCRIPTOR_HANDLE srv2Cpu = unifiedSvCpuHandle(
            ctx.st.directPresentSrvHeap,
            ctx.st.directPresentSrvDescriptorSize,
            ctx.frameSlot,
            kUnifiedPostPassesBase + kUnifiedWeatherPrecipOffset,
            2u);
        const D3D12_GPU_DESCRIPTOR_HANDLE srvGpuBase = unifiedSvGpuHandle(
            ctx.st.directPresentSrvHeap,
            ctx.st.directPresentSrvDescriptorSize,
            ctx.frameSlot,
            kUnifiedPostPassesBase + kUnifiedWeatherPrecipOffset,
            0u);
        const D3D12_GPU_DESCRIPTOR_HANDLE depthSrvGpu = unifiedSvGpuHandle(
            ctx.st.directPresentSrvHeap,
            ctx.st.directPresentSrvDescriptorSize,
            ctx.frameSlot,
            kUnifiedPostPassesBase + kUnifiedWeatherPrecipOffset,
            1u);

        D3D12_SHADER_RESOURCE_VIEW_DESC depthSrv = {};
        depthSrv.Format = DXGI_FORMAT_R32_FLOAT;
        depthSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        depthSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        depthSrv.Texture2D.MipLevels = 1u;
        ctx.st.directPresentDevice->CreateShaderResourceView(shelterTex, &depthSrv, srv0Cpu);
        ctx.st.directPresentDevice->CreateShaderResourceView(ctx.sceneDepthRes, &depthSrv, srv1Cpu);

        D3D12_SHADER_RESOURCE_VIEW_DESC snowSrv = {};
        snowSrv.Format = DXGI_FORMAT_R8_UNORM;
        snowSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        snowSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        snowSrv.Texture2D.MostDetailedMip = 0u;
        snowSrv.Texture2D.MipLevels = kSnowAtlasMips;
        ctx.st.directPresentDevice->CreateShaderResourceView(snowAtlasTex, &snowSrv, srv2Cpu);

        constexpr D3D12_RESOURCE_STATES kPrecipDepthSrv =
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        D3D12_RESOURCE_BARRIER depthToSrv = {};
        depthToSrv.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        depthToSrv.Transition.pResource = ctx.sceneDepthRes;
        depthToSrv.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        depthToSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
        depthToSrv.Transition.StateAfter = kPrecipDepthSrv;
        ctx.cmdList->ResourceBarrier(1u, &depthToSrv);
        ++ctx.perf.resourceBarrierCalls;
        ++ctx.perf.resourceTransitionsCount;

        D3D12_VIEWPORT vp = {};
        vp.Width = static_cast<float>(ctx.targetWidth);
        vp.Height = static_cast<float>(ctx.targetHeight);
        vp.MinDepth = 0.0f;
        vp.MaxDepth = 1.0f;
        const D3D12_RECT sc = {0, 0, static_cast<LONG>(ctx.targetWidth), static_cast<LONG>(ctx.targetHeight)};

        ctx.cmdList->OMSetRenderTargets(1u, &ctx.hdrRtv, FALSE, nullptr);
        ctx.cmdList->RSSetViewports(1u, &vp);
        ctx.cmdList->RSSetScissorRects(1u, &sc);
        ctx.cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

        // Draw 3D forked animated lightning bolt BEFORE near-camera rain streaks so foreground rain sits in front of the bolt
        if (canDrawLightning)
        {
            const U32 slotIdx = ctx.frameSlot % 3u;
            const std::uint32_t seedHash = static_cast<std::uint32_t>((ctx.weatherSnap.lightningBoltId * 2654435761u) & 0xFFFFu);
            WeatherLightningRootCbCpu lcb{};
            lcb.viewProj = ctx.viewProj;
            lcb.camOriginAndAge = {
                ctx.camOrigin[0], ctx.camOrigin[1], ctx.camOrigin[2],
                ctx.weatherSnap.lightningAgeSec};
            lcb.viewportInvAndRevZ = {
                1.0f / static_cast<float>(ctx.targetWidth),
                1.0f / static_cast<float>(ctx.targetHeight),
                ctx.reverseZ ? 1.0f : 0.0f,
                static_cast<float>(seedHash) * (1.0f / 65535.0f)};
            lcb.boltParams = {
                ctx.weatherSnap.lightningDistanceM,
                ctx.weatherSnap.lightningIsCloudToGround ? 1.0f : 0.0f,
                ctx.weatherSnap.fogExtinction,
                static_cast<float>(ctx.ng.weatherLightningCachedSegCount)};

            ctx.cmdList->SetGraphicsRootSignature(ctx.ng.weatherLightningRootSig);
            ctx.cmdList->SetPipelineState(lightningPso);
            ctx.cmdList->SetGraphicsRoot32BitConstants(
                0u, static_cast<UINT>(sizeof(WeatherLightningRootCbCpu) / 4u), &lcb, 0u);
            ctx.cmdList->SetGraphicsRootDescriptorTable(1u, depthSrvGpu);
            ctx.cmdList->SetGraphicsRootShaderResourceView(
                2u, ctx.ng.weatherLightningSegUpload[slotIdx]->GetGPUVirtualAddress());
            ctx.cmdList->DrawInstanced(6u, ctx.ng.weatherLightningCachedSegCount, 0u, 0u);
            ++ctx.perf.drawInstancedCount;
            ++ctx.perf.psoSwitchCount;
        }

        if (canDrawSpray)
        {
            recordDirectNativeWaterSprayLocked({
                ctx.ng, ctx.perf, ctx.cmdList, ctx.viewProj, ctx.camOrigin, ctx.waterHeightZ,
                weatherFoamSprayTint(ctx), ctx.weatherSnap.fogExtinction,
                ctx.targetWidth, ctx.targetHeight, ctx.targetRtvFormat,
                {ctx.ng.weatherShelterAnchorWorld[0],
                 ctx.ng.weatherShelterAnchorWorld[1],
                 ctx.ng.weatherShelterAnchorWorld[2] + kShelterTopOffsetM,
                 useShelter ? kShelterRangeZM : 0.0f},
                srvGpuBase});
        }

        if (canDrawPrecip)
        {
            const float rainIntensity = std::clamp(ctx.weatherSnap.rainIntensity, 0.0f, 1.0f);
            const float snowIntensity = std::clamp(ctx.weatherSnap.snowIntensity, 0.0f, 1.0f);
            const float hailIntensity = std::clamp(ctx.weatherSnap.hailIntensity, 0.0f, 1.0f);
            const U32 packedCounts = (rainCount & 0x7FFFu) | ((snowCount & 0x7FFFu) << 15u);
            float hailMod20 = std::fmod(std::max(0.0f, ctx.weatherSnap.precipHailFallOffsetM), 20.0f);
            if (!std::isfinite(hailMod20)) hailMod20 = 0.0f;
            const U32 hailIntU15 = static_cast<U32>(std::clamp(std::lround(hailIntensity * 32767.0f), 0l, 32767l));
            const U32 hailFallU15 = static_cast<U32>(std::clamp(std::lround((hailMod20 / 20.0f) * 32767.0f), 0l, 32767l));
            const U32 packedHail = (hailIntU15 & 0x7FFFu) | ((hailFallU15 & 0x7FFFu) << 15u);
            float packedCountsF = 0.0f;
            float packedHailF = 0.0f;
            std::memcpy(&packedCountsF, &packedCounts, sizeof(float));
            std::memcpy(&packedHailF, &packedHail, sizeof(float));
            // Rain shows the sky behind it, so it is seen as brighter than snow in the same light.
            const float rainShare = rainIntensity / std::max(rainIntensity + snowIntensity + hailIntensity, 1.0e-4f);
            const std::array<float, 3> tint = weatherParticleTint(ctx, 1.0f + 0.5f * rainShare);

            const float camVx = std::clamp(ctx.camDeltaPerFrame[0] * 60.0f, -8.0f, 8.0f);
            const float camVy = std::clamp(ctx.camDeltaPerFrame[1] * 60.0f, -8.0f, 8.0f);
            const float camVz = std::clamp(ctx.camDeltaPerFrame[2] * 60.0f, -8.0f, 8.0f);

            const U32 flags =
                (useShelter ? 1u : 0u) |
                (ctx.weatherSnap.coastalFrontActive ? 2u : 0u);

            WeatherPrecipRootCbCpu cb{};
            cb.viewProj = ctx.viewProj;
            cb.camOriginAndTime = {
                ctx.camOrigin[0], ctx.camOrigin[1], ctx.camOrigin[2],
                ctx.weatherSnap.weatherTimeSec};
            // Match WeatherDirector aerodynamic drag curve so streak tilt aligns 100% with integrated advection.
            const float rawWx = std::clamp(ctx.weatherSnap.windXY[0], -32.0f, 32.0f);
            const float rawWy = std::clamp(ctx.weatherSnap.windXY[1], -32.0f, 32.0f);
            const float rawWMag = std::sqrt(rawWx * rawWx + rawWy * rawWy);
            const float pScale = (rawWMag > 1e-4f) ? (0.26f / (1.0f + rawWMag * 0.055f)) : 0.0f;
            cb.windAndFall = {
                rawWx * pScale,
                rawWy * pScale,
                3.8f + rainIntensity * 2.4f,
                rainIntensity};
            cb.rainTintAndSize = {
                tint[0], tint[1], tint[2],
                std::clamp(ctx.weatherSnap.rainDropSize, 0.4f, 1.8f)};
            cb.camVelAndShutter = {camVx, camVy, camVz, 0.036f};
            cb.boxSizeAndNearFade = {24.0f, 24.0f, 20.0f, 0.65f};
            cb.snowParams = {
                snowIntensity,
                std::clamp(ctx.weatherSnap.snowSwirl, 0.0f, 1.0f),
                0.55f + snowIntensity * 0.55f,
                packedHailF};
            cb.shelterParams = {
                ctx.ng.weatherShelterAnchorWorld[0],
                ctx.ng.weatherShelterAnchorWorld[1],
                ctx.ng.weatherShelterAnchorWorld[2] + kShelterTopOffsetM,
                useShelter ? kShelterRangeZM : 0.0f};
            cb.frontOriginAndDir = {
                ctx.weatherSnap.coastalFrontOriginXY[0],
                ctx.weatherSnap.coastalFrontOriginXY[1],
                ctx.weatherSnap.coastalFrontDirXY[0],
                ctx.weatherSnap.coastalFrontDirXY[1]};
            cb.frontStateAndFlags = {
                ctx.weatherSnap.coastalFrontPosAlongDir,
                std::clamp(ctx.weatherSnap.coastalFrontHalfWidth, 4.0f, 1000.0f),
                static_cast<float>(flags),
                packedCountsF};
            cb.viewportInvAndRevZ = {
                1.0f / static_cast<float>(ctx.targetWidth),
                1.0f / static_cast<float>(ctx.targetHeight),
                ctx.reverseZ ? 1.0f : 0.0f,
                std::isfinite(ctx.waterHeightZ) ? ctx.waterHeightZ : -10000.0f};
            cb.precipDrift = {
                ctx.weatherSnap.precipWindDriftXY[0],
                ctx.weatherSnap.precipWindDriftXY[1],
                ctx.weatherSnap.precipRainFallOffsetM,
                ctx.weatherSnap.precipSnowFallOffsetM};

            ctx.cmdList->SetGraphicsRootSignature(ctx.ng.weatherPrecipRootSig);
            ctx.cmdList->SetPipelineState(precipPso);
            ctx.cmdList->SetGraphicsRoot32BitConstants(
                0u, static_cast<UINT>(sizeof(WeatherPrecipRootCbCpu) / 4u), &cb, 0u);
            ctx.cmdList->SetGraphicsRootDescriptorTable(1u, srvGpuBase);
            ctx.cmdList->DrawInstanced(6u, totalCount, 0u, 0u);
            ++ctx.perf.drawInstancedCount;
            ++ctx.perf.psoSwitchCount;
        }

        if (canDrawAtmoFx)
        {
            const U32 slotIdx = ctx.frameSlot % 3u;
            const std::array<float, 3> tint = weatherParticleTint(ctx, 1.0f);

            const U32 atmoFlags =
                (useShelter ? 1u : 0u) |
                (ctx.weatherSnap.coastalFrontActive ? 2u : 0u) |
                (ctx.weatherSnap.rainSplashesAndDripsEnabled ? 4u : 0u) |
                (ctx.weatherSnap.hasSnowSpindrift() ? 8u : 0u) |
                (ctx.weatherSnap.hasColdBreath() ? 16u : 0u);

            WeatherAtmoFxCbCpu acb{};
            acb.viewProj = ctx.viewProj;
            acb.camOriginAndTime = {
                ctx.camOrigin[0], ctx.camOrigin[1], ctx.camOrigin[2],
                ctx.weatherSnap.weatherTimeSec};
            acb.windAndRain = {
                std::clamp(ctx.weatherSnap.windXY[0], -32.0f, 32.0f),
                std::clamp(ctx.weatherSnap.windXY[1], -32.0f, 32.0f),
                std::clamp(ctx.weatherSnap.rainIntensity, 0.0f, 1.0f),
                std::clamp(ctx.weatherSnap.wetness, 0.0f, 1.0f)};
            acb.tintAndSnow = {
                tint[0], tint[1], tint[2],
                std::clamp(ctx.weatherSnap.snowIntensity, 0.0f, 1.0f)};
            acb.shelterParams = {
                ctx.ng.weatherShelterAnchorWorld[0],
                ctx.ng.weatherShelterAnchorWorld[1],
                ctx.ng.weatherShelterAnchorWorld[2] + kShelterTopOffsetM,
                useShelter ? kShelterRangeZM : 0.0f};
            acb.frontOriginAndDir = {
                ctx.weatherSnap.coastalFrontOriginXY[0],
                ctx.weatherSnap.coastalFrontOriginXY[1],
                ctx.weatherSnap.coastalFrontDirXY[0],
                ctx.weatherSnap.coastalFrontDirXY[1]};
            acb.frontStateAndWater = {
                ctx.weatherSnap.coastalFrontPosAlongDir,
                std::clamp(ctx.weatherSnap.coastalFrontHalfWidth, 4.0f, 1000.0f),
                static_cast<float>(atmoFlags),
                std::isfinite(ctx.waterHeightZ) ? ctx.waterHeightZ : -10000.0f};
            acb.viewportInvAndRevZ = {
                1.0f / static_cast<float>(ctx.targetWidth),
                1.0f / static_cast<float>(ctx.targetHeight),
                ctx.reverseZ ? 1.0f : 0.0f,
                std::clamp(ctx.weatherSnap.snowCover, 0.0f, 1.0f)};
            acb.counts = {
                static_cast<float>(atmoSplashCount),
                static_cast<float>(atmoDripCount),
                static_cast<float>(atmoSpindriftCount),
                static_cast<float>(atmoBreathPuffCount)};
            acb.spindriftDrift = {
                ctx.weatherSnap.spindriftDriftXY[0],
                ctx.weatherSnap.spindriftDriftXY[1],
                ctx.weatherSnap.diamondDustDriftXY[0],
                ctx.weatherSnap.diamondDustDriftXY[1]};
            acb.thermalFxParams = {
                std::clamp(ctx.weatherSnap.temperatureC, -25.0f, 45.0f),
                ctx.weatherSnap.hasHeatSteam() ? std::clamp(ctx.weatherSnap.heatSteamIntensity, 0.0f, 1.0f) : 0.0f,
                ctx.weatherSnap.hasDiamondDust() ? std::clamp(ctx.weatherSnap.diamondDustIntensity, 0.0f, 1.0f) : 0.0f,
                static_cast<float>(atmoThermalCount)};
            for (U32 bi = 0u; bi < localBreathEmitterCount; ++bi)
            {
                acb.breathPosAndRate[bi] = localBreathEmitters[bi].mouthPosAndRate;
                acb.breathDirAndPhase[bi] = localBreathEmitters[bi].fwdDirAndPhase;
            }
            std::memcpy(gWeatherAtmoFxGpu.cbMapped[slotIdx], &acb, sizeof(acb));

            const U32 atmoTotal = atmoSplashCount + atmoDripCount + atmoSpindriftCount + atmoBreathPuffCount + atmoThermalCount;
            ctx.cmdList->SetGraphicsRootSignature(gWeatherAtmoFxGpu.rootSig);
            ctx.cmdList->SetPipelineState(atmoFxPso);
            ctx.cmdList->SetGraphicsRootConstantBufferView(
                0u, gWeatherAtmoFxGpu.cbUpload[slotIdx]->GetGPUVirtualAddress());
            ctx.cmdList->SetGraphicsRootDescriptorTable(1u, srvGpuBase);
            ctx.cmdList->DrawInstanced(6u, atmoTotal, 0u, 0u);
            ++ctx.perf.drawInstancedCount;
            ++ctx.perf.psoSwitchCount;
        }

        if (canDrawIndoorDust)
        {
            const U32 slotIdx = ctx.frameSlot % 3u;
            ID3D12Resource* const froxelTex =
                ctx.ng.volFogHistoryD3D12[ctx.ng.volFogHistoryPingPongIdx % 2u];
            firedodo_dxr_air_light::View dustAirView{};
            ID3D12Resource* dustAirTex =
                ctx.ng.ptReplaceIndirectActiveThisFrame ? firedodoGetDxrAirLight(dustAirView) : nullptr;
            if (dustAirTex != nullptr &&
                !firedodo_dxr_air_light::cameraStayedNear(
                    dustAirView, ctx.camOrigin[0], ctx.camOrigin[1], ctx.camOrigin[2]))
            {
                dustAirTex = nullptr;
            }
            const bool dustShelterReady =
                ctx.weatherShelterCurrentThisFrame &&
                ctx.weatherSnap.shelterOcclusionEnabled &&
                ctx.ng.weatherShelterValid &&
                (ctx.ng.weatherShelterActiveSrvD3D12 != nullptr);
            ID3D12Resource* const dustShelterTex = dustShelterReady ? ctx.ng.weatherShelterActiveSrvD3D12 : nullptr;

            auto dustCpu = [&](U32 localIdx) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
                return unifiedSvCpuHandle(
                    ctx.st.directPresentSrvHeap,
                    ctx.st.directPresentSrvDescriptorSize,
                    ctx.frameSlot,
                    kUnifiedPostPassesBase + kUnifiedIndoorDustOffset,
                    localIdx);
            };
            const D3D12_GPU_DESCRIPTOR_HANDLE dustGpuBase = unifiedSvGpuHandle(
                ctx.st.directPresentSrvHeap,
                ctx.st.directPresentSrvDescriptorSize,
                ctx.frameSlot,
                kUnifiedPostPassesBase + kUnifiedIndoorDustOffset,
                0u);

            D3D12_SHADER_RESOURCE_VIEW_DESC tex3dSrv = {};
            tex3dSrv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            tex3dSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
            tex3dSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            tex3dSrv.Texture3D.MostDetailedMip = 0u;
            tex3dSrv.Texture3D.MipLevels = 1u;

            ctx.st.directPresentDevice->CreateShaderResourceView(dustShelterTex, &depthSrv, dustCpu(0u));
            ctx.st.directPresentDevice->CreateShaderResourceView(ctx.sceneDepthRes, &depthSrv, dustCpu(1u));
            ctx.st.directPresentDevice->CreateShaderResourceView(froxelTex, &tex3dSrv, dustCpu(2u));
            ctx.st.directPresentDevice->CreateShaderResourceView(dustAirTex, &tex3dSrv, dustCpu(3u));

            const float sx = ctx.sunDir[0];
            const float sy = ctx.sunDir[1];
            const float sz = ctx.sunDir[2];
            const float sLenSq = sx * sx + sy * sy + sz * sz;
            const float invSLen = (sLenSq > 1e-6f) ? (1.0f / std::sqrt(sLenSq)) : 0.0f;
            const float sunVis = (invSLen > 0.0f) ? std::clamp((sz * invSLen) * 3.0f, 0.0f, 1.0f) : 0.0f;
            const U32 dustFlags =
                (dustShelterReady ? 1u : 0u) |
                (dustAirTex != nullptr ? 2u : 0u) |
                (froxelTex != nullptr ? 4u : 0u);

            IndoorDustCbCpu dcb{};
            dcb.viewProj = ctx.viewProj;
            dcb.camOriginAndTime = {
                ctx.camOrigin[0], ctx.camOrigin[1], ctx.camOrigin[2],
                ctx.elapsedTimeSec};
            dcb.sunDirAndVis = {
                (invSLen > 0.0f) ? (sx * invSLen) : 0.0f,
                (invSLen > 0.0f) ? (sy * invSLen) : 0.0f,
                (invSLen > 0.0f) ? (sz * invSLen) : 1.0f,
                sunVis};
            dcb.shelterParams = {
                ctx.ng.weatherShelterAnchorWorld[0],
                ctx.ng.weatherShelterAnchorWorld[1],
                ctx.ng.weatherShelterAnchorWorld[2] + 96.0f,
                dustShelterReady ? 192.0f : 0.0f};
            dcb.viewportAndFlags = {
                1.0f / static_cast<float>(ctx.targetWidth),
                1.0f / static_cast<float>(ctx.targetHeight),
                ctx.reverseZ ? 1.0f : 0.0f,
                static_cast<float>(dustFlags)};
            dcb.dustParams = {
                std::clamp(ctx.indoorDustIntensity, 0.0f, 2.0f),
                static_cast<float>(indoorDustMoteCount),
                0.25f,
                128.0f};
            if (dustAirTex != nullptr)
            {
                dcb.airLightRows = firedodo_dxr_air_light::rowsForCamera(
                    dustAirView, ctx.camOrigin[0], ctx.camOrigin[1], ctx.camOrigin[2]);
            }
            std::memcpy(gIndoorDustGpu.cbMapped[slotIdx], &dcb, sizeof(dcb));

            ctx.cmdList->SetGraphicsRootSignature(gIndoorDustGpu.rootSig);
            ctx.cmdList->SetPipelineState(indoorDustPso);
            ctx.cmdList->SetGraphicsRootConstantBufferView(
                0u, gIndoorDustGpu.cbUpload[slotIdx]->GetGPUVirtualAddress());
            ctx.cmdList->SetGraphicsRootDescriptorTable(1u, dustGpuBase);
            ctx.cmdList->DrawInstanced(6u, indoorDustMoteCount, 0u, 0u);
            ++ctx.perf.drawInstancedCount;
            ++ctx.perf.psoSwitchCount;
        }

        D3D12_RESOURCE_BARRIER depthToWrite = {};
        depthToWrite.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        depthToWrite.Transition.pResource = ctx.sceneDepthRes;
        depthToWrite.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        depthToWrite.Transition.StateBefore = kPrecipDepthSrv;
        depthToWrite.Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
        ctx.cmdList->ResourceBarrier(1u, &depthToWrite);
        ++ctx.perf.resourceBarrierCalls;
        ++ctx.perf.resourceTransitionsCount;
        return true;
    }

    namespace
    {
        constexpr U32 kWaterFoamDim  = 512u;
        constexpr U32 kWaterFoamMips = 10u; // 512..1

        // Deterministic seamless 512x512 4-channel RGBA8 lacy sea-foam fallback if weather_water_foam.png is missing:
        // R = dense whitecap core, G = lacy cellular webbing, B = fine micro-bubble erosion, A = streaks along u (one is
        // white where A > 1 - sqrt(share of the water that the streaks cover)).
        void buildFallbackWaterFoam512Rgba8(std::vector<std::uint8_t>& outPixels) noexcept
        {
            outPixels.assign(static_cast<std::size_t>(kWaterFoamDim) * kWaterFoamDim * 4u, 0u);
            auto hash2 = [](S32 x, S32 y, S32 period, U32 seed) noexcept -> float {
                S32 px = x % period; if (px < 0) px += period;
                S32 py = y % period; if (py < 0) py += period;
                U32 h = static_cast<U32>(px) * 374761393u + static_cast<U32>(py) * 668265263u + seed * 1442695041u;
                h = (h ^ (h >> 13u)) * 1274126177u;
                return static_cast<float>((h ^ (h >> 16u)) & 0xFFFFu) * (1.0f / 65535.0f);
            };
            auto worleySmin = [&hash2](float u, float v, S32 cells, U32 seed) noexcept -> float {
                const float gx = u * static_cast<float>(cells);
                const float gy = v * static_cast<float>(cells);
                const S32 cx = static_cast<S32>(std::floor(gx));
                const S32 cy = static_cast<S32>(std::floor(gy));
                constexpr float kSmooth = 8.5f;
                float expAcc = 0.0f;
                for (S32 dy = -1; dy <= 1; ++dy)
                {
                    for (S32 dx = -1; dx <= 1; ++dx)
                    {
                        const S32 nx = cx + dx;
                        const S32 ny = cy + dy;
                        const float px = static_cast<float>(nx) + 0.14f + 0.72f * hash2(nx, ny, cells, seed);
                        const float py = static_cast<float>(ny) + 0.14f + 0.72f * hash2(nx, ny, cells, seed + 17u);
                        const float rad = 0.34f + 0.28f * hash2(nx, ny, cells, seed + 53u);
                        const float ddx = gx - px;
                        const float ddy = gy - py;
                        const float dNorm = std::min(std::sqrt(ddx * ddx + ddy * ddy) / rad, 3.0f);
                        expAcc += std::exp(-kSmooth * dNorm);
                    }
                }
                return -std::log(std::max(expAcc, 1e-8f)) / kSmooth;
            };
            auto ss = [](float e0, float e1, float x) noexcept -> float {
                const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
                return t * t * (3.0f - 2.0f * t);
            };
            for (U32 y = 0u; y < kWaterFoamDim; ++y)
            {
                const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(kWaterFoamDim);
                for (U32 x = 0u; x < kWaterFoamDim; ++x)
                {
                    const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(kWaterFoamDim);
                    const float h0 = ss(0.58f, 1.04f, worleySmin(u, v, 6, 101u));
                    const float h1 = ss(0.55f, 1.00f, worleySmin(u, v, 14, 202u));
                    const float h2 = ss(0.50f, 0.96f, worleySmin(u, v, 28, 303u));
                    const float laceG = std::clamp(h0 * (0.30f + 0.70f * h1) * (0.45f + 0.55f * h2), 0.0f, 1.0f);
                    const float coreR = std::clamp(std::max(h0 * 0.75f + h1 * 0.35f, laceG * 0.85f), 0.0f, 1.0f);
                    const float microB = std::clamp(h1 * 0.45f + h2 * 0.55f, 0.0f, 1.0f);
                    const float lane = (v + 0.011f * std::sin(6.2831853f * u) + 0.004f * std::sin(18.849556f * (u + 0.2f))) * 24.0f;
                    const S32 streak = static_cast<S32>(std::floor(lane));
                    const float strong = (0.45f + 0.55f * hash2(streak, 7, 24, 404u)) *
                        (0.7f + 0.3f * std::sin(6.2831853f * (u + hash2(streak, 3, 24, 505u))));
                    const float streakA = std::clamp(1.0f - std::fabs(lane - static_cast<float>(streak) - 0.5f) * 5.0f, 0.0f, 1.0f) * strong;
                    const std::size_t off = (static_cast<std::size_t>(y) * kWaterFoamDim + x) * 4u;
                    outPixels[off + 0u] = static_cast<std::uint8_t>(std::clamp(coreR * 255.0f + 0.5f, 0.0f, 255.0f));
                    outPixels[off + 1u] = static_cast<std::uint8_t>(std::clamp(laceG * 255.0f + 0.5f, 0.0f, 255.0f));
                    outPixels[off + 2u] = static_cast<std::uint8_t>(std::clamp(microB * 255.0f + 0.5f, 0.0f, 255.0f));
                    outPixels[off + 3u] = static_cast<std::uint8_t>(std::clamp(streakA * 255.0f + 0.5f, 0.0f, 255.0f));
                }
            }
        }

        // Load LGPL 512x512 4-channel RGBA8 tileable sea-foam PNG (user settings override -> skins/default/textures -> fallback).
        bool loadWaterFoamPngTo512Rgba8(std::vector<std::uint8_t>& outPixels) noexcept
        {
            if (!gDirUtilp)
            {
                return false;
            }
            const std::string candidates[2] = {
                gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, "weather_water_foam.png"),
                gDirUtilp->getExpandedFilename(LL_PATH_SKINS, "default/textures", "weather_water_foam.png")
            };
            for (const std::string& path : candidates)
            {
                if (path.empty()) continue;
                try
                {
                    LLPointer<LLImagePNG> pngImg = new LLImagePNG;
                    LLPointer<LLImageRaw> rawImg = new LLImageRaw;
                    if (!pngImg->load(path) || !pngImg->decode(rawImg, 0.0f))
                    {
                        continue;
                    }
                    const U8* src = rawImg->getData();
                    const S32 w = rawImg->getWidth();
                    const S32 h = rawImg->getHeight();
                    const S32 c = rawImg->getComponents();
                    if (!src || w <= 0 || h <= 0 || c <= 0)
                    {
                        continue;
                    }
                    auto sampleRgba = [src, w, h, c](S32 sx, S32 sy) noexcept -> std::array<float, 4> {
                        const S32 cx = std::clamp(sx, 0, w - 1);
                        // LLImageRaw stores PNG rows bottom-up; flip to top-down D3D12 UV.
                        const S32 cy = std::clamp((h - 1) - sy, 0, h - 1);
                        const U8* p = src + (static_cast<std::size_t>(cy) * static_cast<std::size_t>(w) + static_cast<std::size_t>(cx)) * static_cast<std::size_t>(c);
                        if (c >= 4)
                        {
                            return {
                                static_cast<float>(p[0]) * (1.0f / 255.0f),
                                static_cast<float>(p[1]) * (1.0f / 255.0f),
                                static_cast<float>(p[2]) * (1.0f / 255.0f),
                                static_cast<float>(p[3]) * (1.0f / 255.0f)};
                        }
                        if (c == 3)
                        {
                            const float r = static_cast<float>(p[0]) * (1.0f / 255.0f);
                            const float g = static_cast<float>(p[1]) * (1.0f / 255.0f);
                            const float b = static_cast<float>(p[2]) * (1.0f / 255.0f);
                            return {r, g, b, 0.0f};
                        }
                        const float l = static_cast<float>(p[0]) * (1.0f / 255.0f);
                        const float lace = std::clamp((l - 0.18f) * 1.35f, 0.0f, 1.0f);
                        return {l, lace, l, 0.0f};
                    };
                    outPixels.assign(static_cast<std::size_t>(kWaterFoamDim) * kWaterFoamDim * 4u, 0u);
                    if (w == static_cast<S32>(kWaterFoamDim) && h == static_cast<S32>(kWaterFoamDim))
                    {
                        for (U32 y = 0u; y < kWaterFoamDim; ++y)
                        {
                            for (U32 x = 0u; x < kWaterFoamDim; ++x)
                            {
                                const auto v = sampleRgba(static_cast<S32>(x), static_cast<S32>(y));
                                const std::size_t off = (static_cast<std::size_t>(y) * kWaterFoamDim + x) * 4u;
                                for (U32 ch = 0u; ch < 4u; ++ch)
                                {
                                    outPixels[off + ch] = static_cast<std::uint8_t>(std::clamp(v[ch] * 255.0f + 0.5f, 0.0f, 255.0f));
                                }
                            }
                        }
                    }
                    else
                    {
                        for (U32 y = 0u; y < kWaterFoamDim; ++y)
                        {
                            const float fy = ((static_cast<float>(y) + 0.5f) / static_cast<float>(kWaterFoamDim)) * static_cast<float>(h) - 0.5f;
                            const S32 y0 = static_cast<S32>(std::floor(fy));
                            const float wy = fy - static_cast<float>(y0);
                            for (U32 x = 0u; x < kWaterFoamDim; ++x)
                            {
                                const float fx = ((static_cast<float>(x) + 0.5f) / static_cast<float>(kWaterFoamDim)) * static_cast<float>(w) - 0.5f;
                                const S32 x0 = static_cast<S32>(std::floor(fx));
                                const float wx = fx - static_cast<float>(x0);
                                const auto v00 = sampleRgba(x0, y0);
                                const auto v10 = sampleRgba(x0 + 1, y0);
                                const auto v01 = sampleRgba(x0, y0 + 1);
                                const auto v11 = sampleRgba(x0 + 1, y0 + 1);
                                const std::size_t off = (static_cast<std::size_t>(y) * kWaterFoamDim + x) * 4u;
                                for (U32 ch = 0u; ch < 4u; ++ch)
                                {
                                    const float val = (v00[ch] * (1.0f - wx) + v10[ch] * wx) * (1.0f - wy) +
                                                      (v01[ch] * (1.0f - wx) + v11[ch] * wx) * wy;
                                    outPixels[off + ch] = static_cast<std::uint8_t>(std::clamp(val * 255.0f + 0.5f, 0.0f, 255.0f));
                                }
                            }
                        }
                    }
                    return true;
                }
                catch (...)
                {
                }
            }
            return false;
        }
    } // anonymous namespace

    bool ensureAndSyncDirectNativeWaterFoamLocked(
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng,
        D3D12FramePerfStats& perf,
        ID3D12GraphicsCommandList* cmdList,
        U32 frameSlot) noexcept
    {
        if (ng.weatherWaterFoamUploaded &&
            ng.weatherWaterFoamD3D12 != nullptr &&
            ng.lastBoundWaterFoam == ng.weatherWaterFoamD3D12 &&
            ng.lastBoundWaterFoamHeap == st.directPresentSrvMasterHeap)
        {
            return true;
        }
        ID3D12Device* dev = st.directPresentDevice;
        if (!dev || !cmdList || !st.directPresentSrvMasterHeap || !st.directPresentSrvHeap ||
            st.directPresentSrvDescriptorSize == 0u)
        {
            return false;
        }

        if (!ng.weatherWaterFoamUploaded)
        {
            D3D12_RESOURCE_DESC texDesc = {};
            texDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            texDesc.Width = kWaterFoamDim;
            texDesc.Height = kWaterFoamDim;
            texDesc.DepthOrArraySize = 1u;
            texDesc.MipLevels = static_cast<UINT16>(kWaterFoamMips);
            texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            texDesc.SampleDesc.Count = 1u;
            texDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
            texDesc.Flags = D3D12_RESOURCE_FLAG_NONE;

            if (!ng.weatherWaterFoamD3D12)
            {
                D3D12_HEAP_PROPERTIES defHeap = {};
                defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
                defHeap.CreationNodeMask = 1u;
                defHeap.VisibleNodeMask = 1u;
                if (FAILED(dev->CreateCommittedResource(
                        &defHeap, D3D12_HEAP_FLAG_NONE, &texDesc,
                        D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                        IID_PPV_ARGS(&ng.weatherWaterFoamD3D12))) ||
                    !ng.weatherWaterFoamD3D12)
                {
                    return false;
                }
                (void)ng.weatherWaterFoamD3D12->SetName(L"Firedodo_WaterFoam512_RGBA8");
            }

            D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprints[kWaterFoamMips] = {};
            UINT numRows[kWaterFoamMips] = {};
            UINT64 rowSizes[kWaterFoamMips] = {};
            UINT64 totalUploadBytes = 0u;
            dev->GetCopyableFootprints(
                &texDesc, 0u, kWaterFoamMips, 0u, footprints, numRows, rowSizes, &totalUploadBytes);
            if (totalUploadBytes == 0u)
            {
                return false;
            }

            if (!ng.weatherWaterFoamUpload)
            {
                D3D12_HEAP_PROPERTIES upHeap = {};
                upHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
                upHeap.CreationNodeMask = 1u;
                upHeap.VisibleNodeMask = 1u;
                D3D12_RESOURCE_DESC upDesc = {};
                upDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                upDesc.Width = totalUploadBytes;
                upDesc.Height = 1u;
                upDesc.DepthOrArraySize = 1u;
                upDesc.MipLevels = 1u;
                upDesc.Format = DXGI_FORMAT_UNKNOWN;
                upDesc.SampleDesc.Count = 1u;
                upDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                if (FAILED(dev->CreateCommittedResource(
                        &upHeap, D3D12_HEAP_FLAG_NONE, &upDesc,
                        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                        IID_PPV_ARGS(&ng.weatherWaterFoamUpload))) ||
                    !ng.weatherWaterFoamUpload)
                {
                    return false;
                }
                (void)ng.weatherWaterFoamUpload->SetName(L"Firedodo_WaterFoam512Upload");
            }

            std::vector<std::uint8_t> mipBuf;
            if (!loadWaterFoamPngTo512Rgba8(mipBuf))
            {
                buildFallbackWaterFoam512Rgba8(mipBuf);
            }

            void* mapped = nullptr;
            const D3D12_RANGE readNone{0u, 0u};
            if (FAILED(ng.weatherWaterFoamUpload->Map(0u, &readNone, &mapped)) || !mapped)
            {
                return false;
            }
            auto* dstBase = static_cast<std::uint8_t*>(mapped);
            std::memset(dstBase, 0, static_cast<std::size_t>(totalUploadBytes));

            std::vector<std::uint8_t> curMip = std::move(mipBuf);
            std::vector<std::uint8_t> nextMip;
            U32 curDim = kWaterFoamDim;
            for (U32 m = 0u; m < kWaterFoamMips; ++m)
            {
                const auto& fp = footprints[m];
                const std::size_t rowBytes = static_cast<std::size_t>(curDim) * 4u;
                for (U32 y = 0u; y < curDim; ++y)
                {
                    std::memcpy(
                        dstBase + fp.Offset + static_cast<std::size_t>(y) * fp.Footprint.RowPitch,
                        curMip.data() + static_cast<std::size_t>(y) * rowBytes,
                        rowBytes);
                }
                if (m + 1u < kWaterFoamMips)
                {
                    const U32 nextDim = std::max<U32>(1u, curDim >> 1u);
                    nextMip.resize(static_cast<std::size_t>(nextDim) * nextDim * 4u);
                    for (U32 ny = 0u; ny < nextDim; ++ny)
                    {
                        const U32 sy0 = std::min<U32>(ny * 2u, curDim - 1u);
                        const U32 sy1 = std::min<U32>(sy0 + 1u, curDim - 1u);
                        for (U32 nx = 0u; nx < nextDim; ++nx)
                        {
                            const U32 sx0 = std::min<U32>(nx * 2u, curDim - 1u);
                            const U32 sx1 = std::min<U32>(sx0 + 1u, curDim - 1u);
                            const std::size_t p00 = (static_cast<std::size_t>(sy0) * curDim + sx0) * 4u;
                            const std::size_t p10 = (static_cast<std::size_t>(sy0) * curDim + sx1) * 4u;
                            const std::size_t p01 = (static_cast<std::size_t>(sy1) * curDim + sx0) * 4u;
                            const std::size_t p11 = (static_cast<std::size_t>(sy1) * curDim + sx1) * 4u;
                            const std::size_t dstOff = (static_cast<std::size_t>(ny) * nextDim + nx) * 4u;
                            for (U32 ch = 0u; ch < 4u; ++ch)
                            {
                                const U32 sum =
                                    static_cast<U32>(curMip[p00 + ch]) +
                                    static_cast<U32>(curMip[p10 + ch]) +
                                    static_cast<U32>(curMip[p01 + ch]) +
                                    static_cast<U32>(curMip[p11 + ch]);
                                nextMip[dstOff + ch] = static_cast<std::uint8_t>((sum + 2u) >> 2u);
                            }
                        }
                    }
                    curMip.swap(nextMip);
                    curDim = nextDim;
                }
            }
            ng.weatherWaterFoamUpload->Unmap(0u, nullptr);

            for (U32 m = 0u; m < kWaterFoamMips; ++m)
            {
                D3D12_TEXTURE_COPY_LOCATION dstLoc = {};
                dstLoc.pResource = ng.weatherWaterFoamD3D12;
                dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                dstLoc.SubresourceIndex = m;

                D3D12_TEXTURE_COPY_LOCATION srcLoc = {};
                srcLoc.pResource = ng.weatherWaterFoamUpload;
                srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                srcLoc.PlacedFootprint = footprints[m];

                cmdList->CopyTextureRegion(&dstLoc, 0u, 0u, 0u, &srcLoc, nullptr);
            }

            D3D12_RESOURCE_BARRIER toSrv = {};
            toSrv.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            toSrv.Transition.pResource = ng.weatherWaterFoamD3D12;
            toSrv.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            toSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
            toSrv.Transition.StateAfter =
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            cmdList->ResourceBarrier(1u, &toSrv);
            ++perf.resourceBarrierCalls;
            ++perf.resourceTransitionsCount;
            ng.weatherWaterFoamUploaded = true;
        }

        if (ng.weatherWaterFoamUploaded &&
            ng.weatherWaterFoamD3D12 != nullptr &&
            (ng.lastBoundWaterFoam != ng.weatherWaterFoamD3D12 ||
             ng.lastBoundWaterFoamHeap != st.directPresentSrvMasterHeap))
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
            srvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srvDesc.Texture2D.MostDetailedMip = 0u;
            srvDesc.Texture2D.MipLevels = kWaterFoamMips;

            D3D12_CPU_DESCRIPTOR_HANDLE masterCpu =
                st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
            masterCpu.ptr += static_cast<SIZE_T>(kDirectNativeWaterFoamSrvSlot) *
                             st.directPresentSrvDescriptorSize;
            dev->CreateShaderResourceView(ng.weatherWaterFoamD3D12, &srvDesc, masterCpu);
            firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWaterFoamSrvSlot);

            const D3D12_CPU_DESCRIPTOR_HANDLE curSlotCpu = unifiedSvCpuHandle(
                st.directPresentSrvHeap, st.directPresentSrvDescriptorSize,
                frameSlot % kDirectNativeSrvFrameRegionCount, 0u, kDirectNativeWaterFoamSrvSlot);
            dev->CopyDescriptorsSimple(
                1u, curSlotCpu, masterCpu, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

            ng.lastBoundWaterFoam = ng.weatherWaterFoamD3D12;
            ng.lastBoundWaterFoamHeap = st.directPresentSrvMasterHeap;
        }
        return ng.weatherWaterFoamUploaded;
    }
} // namespace firedodo_d3d12_cutover
