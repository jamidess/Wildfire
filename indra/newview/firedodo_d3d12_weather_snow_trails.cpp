// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_weather_snow_trails.cpp
 * @brief Native D3D12 Weather Phase 5 Persistent World-Anchored Snow Trail Simulation (SRV 8199u).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_weather_snow_trails.h"
#include "firedodo_d3d12_nextgen_state_internal.h"
#include "firedodo_d3d12_core_shared_internal.h"
#include "firedodo_d3d12_pipelines_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

namespace firedodo_d3d12_cutover
{
    namespace
    {
        struct alignas(256) SnowTrailSimCbCpu
        {
            // .xy = snapped world center XY, .z = spanM (24 or 36), .w = invSpanM
            std::array<float, 4> originAndSpan{0.0f, 0.0f, 32.0f, 1.0f / 32.0f};
            // .x = float(shiftTexelX), .y = float(shiftTexelY), .z = curRefZ, .w = deltaRefZ (curRefZ - prevRefZ)
            std::array<float, 4> shiftAndRefZ{0.0f, 0.0f, 0.0f, 0.0f};
            // .x = dtSec, .y = snowIntensity [0..1], .z = snowCover [0..1], .w = rainIntensity [0..1]
            std::array<float, 4> simTimingAndRates{0.016f, 0.0f, 0.0f, 0.0f};
            // .x = shelterSnapX, .y = shelterSnapY, .z = shelterTopZ, .w = shelterRangeZ (0 if inactive)
            std::array<float, 4> shelterBounds{0.0f, 0.0f, 0.0f, 0.0f};
            // .x = dim (512 or 1024), .y = stampCount (0..64), .z = flags (bit0=reset, bit1=shelterValid), .w = frameCount
            std::array<std::uint32_t, 4> dimsAndFlags{512u, 0u, 1u, 0u};
        };
        static_assert(sizeof(SnowTrailSimCbCpu) == 256u, "SnowTrailSimCbCpu must be 256B aligned");

        struct SnowTrailStampMailbox
        {
            std::mutex mtx;
            std::array<FiredodoD3D12NativeCutoverState::SnowTrailStampCpu48, kDirectNativeMaxSnowTrailStamps> stamps{};
            U32 count = 0u;
            std::array<float, 3> anchorWorld{0.0f, 0.0f, 0.0f};
            bool anchorValid = false;
        };

        SnowTrailStampMailbox& snowTrailMailbox() noexcept
        {
            static SnowTrailStampMailbox sMailbox;
            return sMailbox;
        }

        U32 copyPublishedSnowTrailStamps(
            FiredodoD3D12NativeCutoverState::SnowTrailStampCpu48* dst,
            U32 maxCount) noexcept
        {
            auto& mb = snowTrailMailbox();
            std::lock_guard<std::mutex> lk(mb.mtx);
            const U32 n = std::min(mb.count, maxCount);
            if (n > 0u && dst != nullptr)
            {
                std::memcpy(dst, mb.stamps.data(), static_cast<std::size_t>(n) * sizeof(mb.stamps[0]));
            }
            return n;
        }

        bool copyPublishedSnowTrailAnchor(std::array<float, 3>& outAnchor) noexcept
        {
            auto& mb = snowTrailMailbox();
            std::lock_guard<std::mutex> lk(mb.mtx);
            if (!mb.anchorValid)
            {
                return false;
            }
            outAnchor = mb.anchorWorld;
            return true;
        }

        // Single-chunk HLSL (< 10 KB, well under MSVC C2026 16 KB limit, clean under DXC -O3 -WX).
        const char* const kSnowTrailSimHlsl = R"(
cbuffer SnowTrailSimCB : register(b0)
{
    float4 uOriginAndSpan;     // .xy = world center XY, .z = spanM, .w = invSpanM
    float4 uShiftAndRefZ;      // .x = shiftX, .y = shiftY, .z = curRefZ, .w = deltaRefZ
    float4 uSimTimingAndRates; // .x = dtSec, .y = snowIntensity, .z = snowCover, .w = rainIntensity
    float4 uShelterBounds;     // .x = snapX, .y = snapY, .z = topZ, .w = rangeZ
    uint4  uDimsAndFlags;      // .x = dim, .y = stampCount, .z = flags (bit0=reset, bit1=shelterValid), .w = frameCount
};

struct SnowTrailStampGpu
{
    float4 currAndPrevXY;   // .xy = currWorldXY, .zw = prevWorldXY
    float4 geomAndStrength; // .x = surfaceWorldZ, .y = halfWidthM, .z = strength [0..1], .w = rimGain
    float4 dirAndShape;     // .xy = footFwdDirXY (unit), .z = halfLengthM, .w = isDraggedFurrow [0..1]
};

Texture2D<float4> gPrevTrail : register(t0);
StructuredBuffer<SnowTrailStampGpu> gStamps : register(t1);
Texture2D<float> gRoofShelter : register(t2);
RWTexture2D<float4> gCurrTrail : register(u0);
SamplerState gLinearClamp : register(s0);

float snowTrailHash21(float2 p)
{
    float3 p3 = frac(float3(p.x, p.y, p.x) * 0.1031f);
    p3 += dot(p3, p3.yzx + 33.33f);
    return frac((p3.x + p3.y) * p3.z);
}

float snowTrailNoise2D(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0f - 2.0f * f);
    float a = snowTrailHash21(i);
    float b = snowTrailHash21(i + float2(1.0f, 0.0f));
    float c = snowTrailHash21(i + float2(0.0f, 1.0f));
    float d = snowTrailHash21(i + float2(1.0f, 1.0f));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

float evalTrailRoofExposure(float2 worldXY, float worldZ)
{
    if ((uDimsAndFlags.z & 2u) == 0u || uShelterBounds.w <= 1.0f)
    {
        return 1.0f;
    }
    if (worldZ >= uShelterBounds.z)
    {
        return 1.0f;
    }
    float2 sUv = float2(
        (worldXY.x - uShelterBounds.x) * (1.0f / 64.0f) + 0.5f,
        0.5f - (worldXY.y - uShelterBounds.y) * (1.0f / 64.0f));
    if (sUv.x <= 0.01f || sUv.x >= 0.99f || sUv.y <= 0.01f || sUv.y >= 0.99f)
    {
        return 1.0f;
    }
    float invRange = rcp(max(uShelterBounds.w, 1.0f));
    float refD = clamp((uShelterBounds.z - (worldZ + 0.35f)) * invRange, 0.0f, 0.9995f);
    float roofD = gRoofShelter.SampleLevel(gLinearClamp, sUv, 0.0f);
    return (roofD >= refD - 1e-4f) ? 1.0f : 0.0f;
}

[numthreads(8, 8, 1)]
void CSWeatherSnowTrailSim(uint3 tid : SV_DispatchThreadID)
{
    const uint dim = uDimsAndFlags.x;
    if (tid.x >= dim || tid.y >= dim)
    {
        return;
    }

    const int dimI = int(dim);
    const int2 shiftI = int2(int(round(uShiftAndRefZ.x)), int(round(uShiftAndRefZ.y)));
    const int2 srcCoord = int2(tid.xy) + shiftI;
    const bool resetHistory = ((uDimsAndFlags.z & 1u) != 0u);
    const bool inPrev = !resetHistory &&
        srcCoord.x >= 0 && srcCoord.y >= 0 &&
        srcCoord.x < dimI && srcCoord.y < dimI;

    float4 prev = inPrev ? gPrevTrail.Load(int3(srcCoord, 0)) : float4(0.0f, 0.0f, 0.0f, 0.0f);
    if (!isfinite(prev.r) || !isfinite(prev.g) || !isfinite(prev.b) || !isfinite(prev.a))
    {
        prev = float4(0.0f, 0.0f, 0.0f, 0.0f);
    }
    const float prevSigW = prev.r + prev.g;
    float relZ = (prevSigW > 1e-4f) ? (prev.b / prevSigW) : 0.0f;
    if (inPrev && prevSigW > 1e-4f)
    {
        relZ -= uShiftAndRefZ.w;
    }

    const float dt = clamp(uSimTimingAndRates.x, 0.0f, 0.25f);
    const float snowInt = saturate(uSimTimingAndRates.y);
    const float snowCov = saturate(uSimTimingAndRates.z);
    const float rainInt = saturate(uSimTimingAndRates.w);

    // Snowfall refilling & melting: persists ~12+ minutes in clear cold weather,
    // refills in ~90-120s in Light Snow, ~50-60s in Heavy Snow, ~30-40s in Blizzard.
    const float lowSnowMelt = (snowCov < 0.08f) ? ((1.0f - snowCov * 12.5f) * 0.45f) : 0.0f;
    const float rainMelt = rainInt * 0.55f;
    const float meltRate = lowSnowMelt + rainMelt;
    const float refillRate = 0.0012f + snowInt * 0.022f + meltRate;

    float comp = max(0.0f, prev.r * exp(-refillRate * dt) - (snowInt * 0.0022f + meltRate * 0.12f) * dt);
    float rim  = max(0.0f, prev.g * exp(-refillRate * 1.35f * dt) - (snowInt * 0.0038f + meltRate * 0.18f) * dt);
    float fresh = max(0.0f, prev.a * exp(-(0.015f + snowInt * 0.045f + meltRate) * dt));

    // Smooth border fade near the outer 5.5% of the trail map so prints fade cleanly before exiting.
    const float2 uv01 = (float2(tid.xy) + 0.5f) / float(dim);
    const float2 edgeD = min(uv01, 1.0f - uv01);
    const float borderFade = smoothstep(0.0f, 0.055f, min(edgeD.x, edgeD.y));
    comp *= borderFade;
    rim *= borderFade;
    fresh *= borderFade;

    const float2 worldXY = uOriginAndSpan.xy + (uv01 - 0.5f) * uOriginAndSpan.z;
    const uint stampCount = min(uDimsAndFlags.y, 64u);

    [loop]
    for (uint i = 0u; i < stampCount; ++i)
    {
        const SnowTrailStampGpu s = gStamps[i];
        const float strength = saturate(s.geomAndStrength.z);
        if (strength <= 0.005f)
        {
            continue;
        }
        const float halfW = max(s.geomAndStrength.y, 0.045f);
        const float halfL = max(s.dirAndShape.z, halfW);
        const float maxR = halfL * 2.15f;

        const float2 currXY = s.currAndPrevXY.xy;
        const float2 prevXY = s.currAndPrevXY.zw;
        const float2 boxMin = min(currXY, prevXY) - maxR;
        const float2 boxMax = max(currXY, prevXY) + maxR;
        if (worldXY.x < boxMin.x || worldXY.x > boxMax.x ||
            worldXY.y < boxMin.y || worldXY.y > boxMax.y)
        {
            continue;
        }

        const float2 ab = currXY - prevXY;
        const float abLenSq = dot(ab, ab);
        const float segT = (abLenSq > 1e-6f) ? saturate(dot(worldXY - prevXY, ab) / abLenSq) : 1.0f;
        const float2 closestXY = prevXY + ab * segT;
        const float2 dVec = worldXY - closestXY;

        float2 fwd = s.dirAndShape.xy;
        const float fwdLenSq = dot(fwd, fwd);
        fwd = (fwdLenSq > 1e-4f) ? (fwd * rsqrt(fwdLenSq)) : float2(1.0f, 0.0f);
        const float2 right = float2(-fwd.y, fwd.x);

        const float along = dot(dVec, fwd);
        const float across = dot(dVec, right);

        // Oriented boot profile (slightly narrower heel, fuller forefoot) transitioning to
        // continuous capsule furrow when sliding/running fast between frames.
        const float furrowBlend = saturate(s.dirAndShape.w);
        const float heelTaper = lerp(0.84f, 1.08f, smoothstep(-halfL, halfL * 0.55f, along));
        const float effHalfW = halfW * lerp(heelTaper, 1.0f, furrowBlend);
        const float effHalfL = lerp(halfL, halfW * 1.15f, furrowBlend);

        const float nx = across / max(effHalfW, 0.04f);
        const float ny = along / max(effHalfL, 0.04f);
        const float eDist = sqrt(nx * nx + ny * ny);
        if (eDist > 2.05f)
        {
            continue;
        }

        // Organic powdery snow grain along the footprint rim & inner edge
        const float grainN = snowTrailNoise2D(worldXY * 7.5f + float2(3.1f, -5.7f));
        const float jitteredDist = eDist + (grainN - 0.5f) * 0.14f;

        const float dep = smoothstep(1.06f, 0.28f, jitteredDist) * strength;
        const float rimGain = clamp(s.geomAndStrength.w, 0.0f, 1.8f);
        const float rimRing =
            smoothstep(0.76f, 1.16f, jitteredDist) *
            (1.0f - smoothstep(1.24f, 1.92f, jitteredDist)) *
            strength * rimGain * (0.78f + 0.44f * grainN);

        if (dep <= 0.004f && rimRing <= 0.004f)
        {
            continue;
        }

        const float stampZ = s.geomAndStrength.x;
        const float shelterExp = evalTrailRoofExposure(worldXY, stampZ);
        if (shelterExp <= 0.01f)
        {
            continue;
        }

        const float sDep = dep * shelterExp;
        const float sRim = rimRing * shelterExp;

        if (sDep > 0.004f)
        {
            if (sDep >= comp * 0.65f || comp < 0.02f)
            {
                relZ = stampZ - uShiftAndRefZ.z;
            }
            comp = max(comp, sDep);
            fresh = max(fresh, sDep);
            // Stepping onto an old rim squashes it flat inside the new depression.
            rim *= (1.0f - sDep * 0.88f);
        }
        if (sRim > 0.004f)
        {
            if (comp < 0.02f && rim < 0.02f)
            {
                relZ = stampZ - uShiftAndRefZ.z;
            }
            rim = max(rim, sRim * (1.0f - comp * 0.85f));
        }
    }

    // Store premultiplied relZ * (outComp + outRim) in .b so hardware bilinear / quintic filtering
    // recovers exact un-bled Z all the way to empty texel borders (eliminates square pixel staircases!).
    const float outComp = saturate(comp);
    const float outRim = saturate(rim);
    const float outSigW = outComp + outRim;
    gCurrTrail[tid.xy] = float4(
        outComp,
        outRim,
        (outSigW > 1e-4f) ? (clamp(relZ, -2048.0f, 2048.0f) * outSigW) : 0.0f,
        saturate(fresh));
}
)";

        bool createSnowTrailTex2D(
            ID3D12Device* dev,
            U32 dim,
            const wchar_t* name,
            ID3D12Resource** outRes) noexcept
        {
            if (*outRes)
            {
                return true;
            }
            D3D12_HEAP_PROPERTIES heap = {};
            heap.Type = D3D12_HEAP_TYPE_DEFAULT;
            heap.CreationNodeMask = 1u;
            heap.VisibleNodeMask = 1u;

            D3D12_RESOURCE_DESC desc = {};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            desc.Width = dim;
            desc.Height = dim;
            desc.DepthOrArraySize = 1u;
            desc.MipLevels = 1u;
            // RGBA32F prevents FP16 round-toward-zero underflow on slow clear-weather decay (0.0012/s at 60-240 FPS)
            // and preserves full vertical stamp Z precision in .b.
            desc.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
            desc.SampleDesc.Count = 1u;
            desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
            desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

            constexpr D3D12_RESOURCE_STATES kInitState =
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            const HRESULT hr = dev->CreateCommittedResource(
                &heap, D3D12_HEAP_FLAG_NONE, &desc,
                kInitState, nullptr, IID_PPV_ARGS(outRes));
            if (FAILED(hr) || !*outRes)
            {
                *outRes = nullptr;
                return false;
            }
            if (name)
            {
                (void)(*outRes)->SetName(name);
            }
            return true;
        }

        void syncSnowTrailUnifiedSrvLocked(
            FiredodoD3D12NativeCutoverState& st,
            DirectNativeNextGenState& ng,
            ID3D12Resource* activeTrailTex,
            U32 frameSlot) noexcept
        {
            ID3D12Device* dev = st.directPresentDevice;
            if (!dev || !st.directPresentSrvMasterHeap || !st.directPresentSrvHeap ||
                st.directPresentSrvDescriptorSize == 0u || !activeTrailTex)
            {
                return;
            }
            if (ng.lastBoundWeatherSnowTrail == activeTrailTex &&
                ng.lastBoundWeatherSnowTrailHeap == st.directPresentSrvMasterHeap)
            {
                return;
            }

            D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
            srvDesc.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
            srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srvDesc.Texture2D.MostDetailedMip = 0u;
            srvDesc.Texture2D.MipLevels = 1u;

            D3D12_CPU_DESCRIPTOR_HANDLE masterCpu =
                st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
            masterCpu.ptr += static_cast<SIZE_T>(kDirectNativeWeatherSnowTrailSrvSlot) *
                             st.directPresentSrvDescriptorSize;
            dev->CreateShaderResourceView(activeTrailTex, &srvDesc, masterCpu);
            firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWeatherSnowTrailSrvSlot);

            const U32 region = frameSlot % kDirectNativeSrvFrameRegionCount;
            const D3D12_CPU_DESCRIPTOR_HANDLE curSlotCpu = unifiedSvCpuHandle(
                st.directPresentSrvHeap, st.directPresentSrvDescriptorSize,
                region, 0u, kDirectNativeWeatherSnowTrailSrvSlot);
            dev->CopyDescriptorsSimple(
                1u, curSlotCpu, masterCpu, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

            ng.lastBoundWeatherSnowTrail = activeTrailTex;
            ng.lastBoundWeatherSnowTrailHeap = st.directPresentSrvMasterHeap;
        }
    } // anonymous namespace

    const char* firedodoGetNativeWeatherSnowTrailSimHlsl() noexcept
    {
        return kSnowTrailSimHlsl;
    }

    void firedodoPublishWeatherSnowTrailStamps(
        const FiredodoD3D12NativeCutoverState::SnowTrailStampCpu48* stamps,
        U32 stampCount) noexcept
    {
        auto& mb = snowTrailMailbox();
        std::lock_guard<std::mutex> lk(mb.mtx);
        const U32 n = (stamps != nullptr) ? std::min(stampCount, kDirectNativeMaxSnowTrailStamps) : 0u;
        if (n > 0u)
        {
            std::memcpy(mb.stamps.data(), stamps, static_cast<std::size_t>(n) * sizeof(mb.stamps[0]));
        }
        mb.count = n;
    }

    void firedodoPublishWeatherSnowTrailAnchor(
        float worldX,
        float worldY,
        float worldZ,
        bool valid) noexcept
    {
        auto& mb = snowTrailMailbox();
        std::lock_guard<std::mutex> lk(mb.mtx);
        mb.anchorValid = valid && std::isfinite(worldX) && std::isfinite(worldY) && std::isfinite(worldZ);
        if (mb.anchorValid)
        {
            mb.anchorWorld = {worldX, worldY, worldZ};
        }
    }

    bool ensureDirectNativeWeatherSnowTrailResourcesLocked(
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng,
        U32 qualityTier) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        if (!dev || ng.weatherSnowTrailInitFailed)
        {
            return false;
        }

        const U32 targetDim = (qualityTier >= 1u) ? 1024u : 512u;
        const float targetSpanM = (qualityTier >= 1u) ? 36.0f : 24.0f;

        // Safely retire old ping-pong textures on live Standard <-> Ultra quality toggle (zero GPU stall).
        if (ng.weatherSnowTrailDim != 0u && ng.weatherSnowTrailDim != targetDim)
        {
            const U64 retireFence = st.directPresentFenceValue + 1u;
            const U64 approxBytes = static_cast<U64>(ng.weatherSnowTrailDim) * ng.weatherSnowTrailDim * 16u;
            for (U32 i = 0u; i < 2u; ++i)
            {
                if (ng.weatherSnowTrailD3D12[i])
                {
                    if (st.directPresentFence != nullptr)
                    {
                        try { st.deferredReleaseQueue.push_back({ng.weatherSnowTrailD3D12[i], retireFence, approxBytes}); }
                        catch (...) { ng.weatherSnowTrailD3D12[i]->Release(); }
                    }
                    else
                    {
                        ng.weatherSnowTrailD3D12[i]->Release();
                    }
                    ng.weatherSnowTrailD3D12[i] = nullptr;
                }
            }
            ng.weatherSnowTrailDim = 0u;
            ng.weatherSnowTrailValid = false;
            ng.weatherSnowTrailFrameCount = 0u;
            ng.weatherSnowTrailWriteIdx = 0u;
            ng.lastBoundWeatherSnowTrail = nullptr;
            ng.lastBoundWeatherSnowTrailHeap = nullptr;
        }

        if (ng.weatherSnowTrailRootSig && ng.weatherSnowTrailSimPso &&
            ng.weatherSnowTrailD3D12[0] && ng.weatherSnowTrailD3D12[1] &&
            ng.weatherSnowTrailDim == targetDim &&
            ng.weatherSnowTrailCbUpload[0] && ng.weatherSnowTrailCbUpload[1] && ng.weatherSnowTrailCbUpload[2] &&
            ng.weatherSnowTrailStampUpload[0] && ng.weatherSnowTrailStampUpload[1] && ng.weatherSnowTrailStampUpload[2])
        {
            ng.weatherSnowTrailSpanM = targetSpanM;
            return true;
        }

        if (!createSnowTrailTex2D(dev, targetDim, L"Firedodo_WeatherSnowTrail0", &ng.weatherSnowTrailD3D12[0]) ||
            !createSnowTrailTex2D(dev, targetDim, L"Firedodo_WeatherSnowTrail1", &ng.weatherSnowTrailD3D12[1]))
        {
            ng.weatherSnowTrailInitFailed = true;
            return false;
        }
        ng.weatherSnowTrailDim = targetDim;
        ng.weatherSnowTrailSpanM = targetSpanM;

        constexpr U64 kStampBufBytes =
            static_cast<U64>(kDirectNativeMaxSnowTrailStamps) *
            sizeof(FiredodoD3D12NativeCutoverState::SnowTrailStampCpu48);

        for (U32 i = 0u; i < 3u; ++i)
        {
            D3D12_HEAP_PROPERTIES upHeap = {};
            upHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
            upHeap.CreationNodeMask = 1u;
            upHeap.VisibleNodeMask = 1u;

            if (!ng.weatherSnowTrailCbUpload[i])
            {
                D3D12_RESOURCE_DESC cbDesc = {};
                cbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                cbDesc.Width = sizeof(SnowTrailSimCbCpu);
                cbDesc.Height = 1u;
                cbDesc.DepthOrArraySize = 1u;
                cbDesc.MipLevels = 1u;
                cbDesc.Format = DXGI_FORMAT_UNKNOWN;
                cbDesc.SampleDesc.Count = 1u;
                cbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                if (FAILED(dev->CreateCommittedResource(
                        &upHeap, D3D12_HEAP_FLAG_NONE, &cbDesc,
                        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                        IID_PPV_ARGS(&ng.weatherSnowTrailCbUpload[i]))) ||
                    !ng.weatherSnowTrailCbUpload[i])
                {
                    ng.weatherSnowTrailInitFailed = true;
                    return false;
                }
                const D3D12_RANGE readNone{0u, 0u};
                if (FAILED(ng.weatherSnowTrailCbUpload[i]->Map(0u, &readNone, &ng.weatherSnowTrailCbMapped[i])) ||
                    !ng.weatherSnowTrailCbMapped[i])
                {
                    ng.weatherSnowTrailInitFailed = true;
                    return false;
                }
            }

            if (!ng.weatherSnowTrailStampUpload[i])
            {
                D3D12_RESOURCE_DESC sbDesc = {};
                sbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                sbDesc.Width = kStampBufBytes;
                sbDesc.Height = 1u;
                sbDesc.DepthOrArraySize = 1u;
                sbDesc.MipLevels = 1u;
                sbDesc.Format = DXGI_FORMAT_UNKNOWN;
                sbDesc.SampleDesc.Count = 1u;
                sbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                if (FAILED(dev->CreateCommittedResource(
                        &upHeap, D3D12_HEAP_FLAG_NONE, &sbDesc,
                        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                        IID_PPV_ARGS(&ng.weatherSnowTrailStampUpload[i]))) ||
                    !ng.weatherSnowTrailStampUpload[i])
                {
                    ng.weatherSnowTrailInitFailed = true;
                    return false;
                }
                const D3D12_RANGE readNone{0u, 0u};
                if (FAILED(ng.weatherSnowTrailStampUpload[i]->Map(0u, &readNone, &ng.weatherSnowTrailStampMapped[i])) ||
                    !ng.weatherSnowTrailStampMapped[i])
                {
                    ng.weatherSnowTrailInitFailed = true;
                    return false;
                }
            }
        }

        if (!ng.weatherSnowTrailRootSig)
        {
            D3D12_DESCRIPTOR_RANGE srvRange = {};
            srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            srvRange.NumDescriptors = 3u;
            srvRange.BaseShaderRegister = 0u;

            D3D12_DESCRIPTOR_RANGE uavRange = {};
            uavRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
            uavRange.NumDescriptors = 1u;
            uavRange.BaseShaderRegister = 0u;

            D3D12_ROOT_PARAMETER params[3] = {};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
            params[0].Descriptor.ShaderRegister = 0u;
            params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[1].DescriptorTable.NumDescriptorRanges = 1u;
            params[1].DescriptorTable.pDescriptorRanges = &srvRange;
            params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[2].DescriptorTable.NumDescriptorRanges = 1u;
            params[2].DescriptorTable.pDescriptorRanges = &uavRange;
            params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_STATIC_SAMPLER_DESC sampler = {};
            sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
            sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            sampler.MaxLOD = D3D12_FLOAT32_MAX;
            sampler.ShaderRegister = 0u;
            sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
            rsDesc.NumParameters = 3u;
            rsDesc.pParameters = params;
            rsDesc.NumStaticSamplers = 1u;
            rsDesc.pStaticSamplers = &sampler;

            ID3DBlob* sigBlob = nullptr;
            ID3DBlob* errBlob = nullptr;
            const HRESULT serHr = D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
            if (errBlob) errBlob->Release();
            if (FAILED(serHr) || !sigBlob)
            {
                if (sigBlob) sigBlob->Release();
                ng.weatherSnowTrailInitFailed = true;
                return false;
            }
            const HRESULT rsHr = dev->CreateRootSignature(
                0u, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(),
                IID_PPV_ARGS(&ng.weatherSnowTrailRootSig));
            sigBlob->Release();
            if (FAILED(rsHr) || !ng.weatherSnowTrailRootSig)
            {
                ng.weatherSnowTrailInitFailed = true;
                return false;
            }
            (void)ng.weatherSnowTrailRootSig->SetName(L"Firedodo_WeatherSnowTrailRootSig");
        }

        return ensurePassPipelines(ng.weatherSnowTrailInitFailed, [&]() noexcept {
            return compileAndCreateSm50ComputePsoLocked(
                dev, ng.weatherSnowTrailRootSig, "weather_snow_trail_sim_cs_v2", kSnowTrailSimHlsl,
                "CSWeatherSnowTrailSim", ng.weatherSnowTrailSimPso);
        });
    }

    bool recordDirectNativeWeatherSnowTrailPassLocked(
        const DirectNativeWeatherSnowTrailContext& ctx) noexcept
    {
        if (!ctx.cmdList || !ctx.st.directPresentDevice || !ctx.st.directPresentSrvHeap ||
            ctx.st.directPresentSrvDescriptorSize == 0u)
        {
            return false;
        }
        if (!ctx.weatherSnap.hasSnowTrails())
        {
            ctx.ng.weatherSnowTrailValid = false;
            return false;
        }

        const U32 qualityTier = (ctx.weatherSnap.snowTrailQuality >= 1u) ? 1u : 0u;
        if (!ensureDirectNativeWeatherSnowTrailResourcesLocked(ctx.st, ctx.ng, qualityTier))
        {
            return false;
        }

        ID3D12Device* dev = ctx.st.directPresentDevice;
        const U32 slot = ctx.frameSlot % kDirectNativeSrvFrameRegionCount;
        const U32 dim = ctx.ng.weatherSnowTrailDim;
        const float spanM = ctx.ng.weatherSnowTrailSpanM;
        const float texelM = spanM / static_cast<float>(dim);

        // Anchor trail map on the user's avatar so orbiting/panning or zooming out up to 48m never shifts
        // or wipes existing footprints; fall back to camera only when avatar is unavailable or > 48m away.
        std::array<float, 3> anchorPos = ctx.camOrigin;
        std::array<float, 3> avAnchor{};
        if (copyPublishedSnowTrailAnchor(avAnchor) &&
            std::isfinite(avAnchor[0]) && std::isfinite(avAnchor[1]) && std::isfinite(avAnchor[2]))
        {
            const float dx = avAnchor[0] - ctx.camOrigin[0];
            const float dy = avAnchor[1] - ctx.camOrigin[1];
            if ((dx * dx + dy * dy) <= (48.0f * 48.0f))
            {
                anchorPos = avAnchor;
            }
        }
        const float curOriginX = std::floor(anchorPos[0] / texelM + 0.5f) * texelM;
        const float curOriginY = std::floor(anchorPos[1] / texelM + 0.5f) * texelM;
        const float curRefZ = std::round(anchorPos[2] / 32.0f) * 32.0f;

        const float nowSec = std::isfinite(ctx.weatherSnap.weatherTimeSec) ? ctx.weatherSnap.weatherTimeSec : 0.0f;
        float dtSec = 0.016f;
        if (ctx.ng.weatherSnowTrailLastTimeSec >= 0.0f)
        {
            const float rawDt = nowSec - ctx.ng.weatherSnowTrailLastTimeSec;
            if (std::isfinite(rawDt) && rawDt >= 0.0f && rawDt <= 0.5f)
            {
                dtSec = std::clamp(rawDt, 0.0f, 0.25f);
            }
        }
        ctx.ng.weatherSnowTrailLastTimeSec = nowSec;

        const bool serialChanged = (ctx.ng.weatherSnowTrailLastResetSerial != ctx.weatherSnap.historyResetSerial);
        ctx.ng.weatherSnowTrailLastResetSerial = ctx.weatherSnap.historyResetSerial;
        (void)serialChanged;

        float shiftX = 0.0f;
        float shiftY = 0.0f;
        float deltaRefZ = 0.0f;
        // V2: Do not wipe persistent footprints/tracks when unrelated weather/fog/cloud/schedule
        // controls bump historyResetSerial; only reset on initial build, teleport, or large anchor jump.
        bool resetHistory = !ctx.ng.weatherSnowTrailValid || ctx.worldTeleported;
        if (!resetHistory)
        {
            shiftX = std::round((curOriginX - ctx.ng.weatherSnowTrailOriginXY[0]) / texelM);
            shiftY = std::round((curOriginY - ctx.ng.weatherSnowTrailOriginXY[1]) / texelM);
            deltaRefZ = curRefZ - ctx.ng.weatherSnowTrailRefZ;
            if (std::fabs(shiftX) >= static_cast<float>(dim) * 0.85f ||
                std::fabs(shiftY) >= static_cast<float>(dim) * 0.85f ||
                std::fabs(deltaRefZ) > 256.0f)
            {
                resetHistory = true;
                shiftX = 0.0f;
                shiftY = 0.0f;
                deltaRefZ = 0.0f;
            }
        }
        ctx.ng.weatherSnowTrailOriginXY = {curOriginX, curOriginY};
        ctx.ng.weatherSnowTrailRefZ = curRefZ;
        if (resetHistory)
        {
            ctx.ng.weatherSnowTrailFrameCount = 0u;
        }
        ++ctx.ng.weatherSnowTrailFrameCount;

        auto* mappedStamps = static_cast<FiredodoD3D12NativeCutoverState::SnowTrailStampCpu48*>(
            ctx.ng.weatherSnowTrailStampMapped[slot]);
        const U32 stampCount = copyPublishedSnowTrailStamps(mappedStamps, kDirectNativeMaxSnowTrailStamps);

        const bool useShelter = ctx.shelterValid &&
            (ctx.ng.weatherShelterDepthD3D12 != nullptr) &&
            (ctx.shelterBounds[3] > 1.0f);

        SnowTrailSimCbCpu cb{};
        cb.originAndSpan = {curOriginX, curOriginY, spanM, 1.0f / spanM};
        cb.shiftAndRefZ = {shiftX, shiftY, curRefZ, deltaRefZ};
        cb.simTimingAndRates = {
            dtSec,
            std::clamp(ctx.weatherSnap.snowIntensity, 0.0f, 1.0f),
            std::clamp(ctx.weatherSnap.snowCover, 0.0f, 1.0f),
            std::clamp(ctx.weatherSnap.rainIntensity, 0.0f, 1.0f)};
        cb.shelterBounds = ctx.shelterBounds;
        cb.dimsAndFlags = {
            dim,
            stampCount,
            (resetHistory ? 1u : 0u) | (useShelter ? 2u : 0u),
            ctx.ng.weatherSnowTrailFrameCount};
        std::memcpy(ctx.ng.weatherSnowTrailCbMapped[slot], &cb, sizeof(cb));

        const U32 scratchBase = kUnifiedPostPassesBase + kUnifiedWeatherSnowTrailOffset;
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

        const U32 writeIdx = ctx.ng.weatherSnowTrailWriteIdx & 1u;
        const U32 readIdx = 1u - writeIdx;

        // Strictly separated SRV block [0..2] and UAV block [3]:
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC prevSrv = {};
            prevSrv.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
            prevSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            prevSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            prevSrv.Texture2D.MipLevels = 1u;
            dev->CreateShaderResourceView(ctx.ng.weatherSnowTrailD3D12[readIdx], &prevSrv, cpuAt(0u));
        }
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC sbSrv = {};
            sbSrv.Format = DXGI_FORMAT_UNKNOWN;
            sbSrv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
            sbSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            sbSrv.Buffer.FirstElement = 0u;
            sbSrv.Buffer.NumElements = kDirectNativeMaxSnowTrailStamps;
            sbSrv.Buffer.StructureByteStride =
                sizeof(FiredodoD3D12NativeCutoverState::SnowTrailStampCpu48);
            dev->CreateShaderResourceView(ctx.ng.weatherSnowTrailStampUpload[slot], &sbSrv, cpuAt(1u));
        }
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC shSrv = {};
            shSrv.Format = DXGI_FORMAT_R32_FLOAT;
            shSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            shSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            shSrv.Texture2D.MipLevels = 1u;
            ID3D12Resource* const activeShelter =
                ctx.ng.weatherShelterActiveSrvD3D12 ? ctx.ng.weatherShelterActiveSrvD3D12 : ctx.ng.weatherShelterDepthD3D12;
            dev->CreateShaderResourceView(
                useShelter ? activeShelter : nullptr,
                &shSrv, cpuAt(2u));
        }
        {
            D3D12_UNORDERED_ACCESS_VIEW_DESC currUav = {};
            currUav.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
            currUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            dev->CreateUnorderedAccessView(ctx.ng.weatherSnowTrailD3D12[writeIdx], nullptr, &currUav, cpuAt(3u));
        }

        constexpr D3D12_RESOURCE_STATES kSrvAll =
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        constexpr D3D12_RESOURCE_STATES kUav = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;

        auto pushTransition = [&](ID3D12Resource* res, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) noexcept {
            D3D12_RESOURCE_BARRIER b = {};
            b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b.Transition.pResource = res;
            b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            b.Transition.StateBefore = before;
            b.Transition.StateAfter = after;
            ctx.cmdList->ResourceBarrier(1u, &b);
            ++ctx.perf.resourceBarrierCalls;
            ++ctx.perf.resourceTransitionsCount;
        };

        pushTransition(ctx.ng.weatherSnowTrailD3D12[writeIdx], kSrvAll, kUav);
        ctx.cmdList->SetComputeRootSignature(ctx.ng.weatherSnowTrailRootSig);
        ctx.cmdList->SetPipelineState(ctx.ng.weatherSnowTrailSimPso);
        ctx.cmdList->SetComputeRootConstantBufferView(0u, ctx.ng.weatherSnowTrailCbUpload[slot]->GetGPUVirtualAddress());
        ctx.cmdList->SetComputeRootDescriptorTable(1u, gpuAt(0u));
        ctx.cmdList->SetComputeRootDescriptorTable(2u, gpuAt(3u));
        ctx.cmdList->Dispatch((dim + 7u) / 8u, (dim + 7u) / 8u, 1u);
        pushTransition(ctx.ng.weatherSnowTrailD3D12[writeIdx], kUav, kSrvAll);

        syncSnowTrailUnifiedSrvLocked(ctx.st, ctx.ng, ctx.ng.weatherSnowTrailD3D12[writeIdx], ctx.frameSlot);

        ctx.ng.weatherSnowTrailWriteIdx = 1u - writeIdx;
        ctx.ng.weatherSnowTrailValid = true;
        return true;
    }

    namespace
    {
        constexpr U32 kSnowBlanketBakeTexW = 512u; // Ring 0: [0..240], Ring 1: [255..511]
        constexpr U32 kSnowBlanketBakeTexH = 264u; // Max(241, 257) = 257 rounded up to 8-thread group

        struct alignas(256) SnowBlanketBakeCbCpu
        {
            std::array<float, 4> camOriginAndWaterZ{};     // xy=camOriginXY, z=camOriginZ, w=waterZ
            std::array<float, 4> weatherShelterBounds{};   // x=anchorX, y=anchorY, z=topZ, w=rangeZ
            std::array<float, 4> weatherSurfaceParams{};   // x=wet, y=snow, z=rain, w=surfFlags
            std::array<float, 4> weatherSnowTrailParams{}; // xy=trailOrigin, z=invSpan, w=snowDepthM
            std::array<float, 4> weatherFlowRainParams{};  // x=flowStr, y=glassStr, z=trailFade, w=p5Flags
            std::array<float, 4> weatherFrontGeo{};        // xy=frontOrigin, zw=frontDir
            std::array<float, 4> weatherFrontTiming{};     // x=frontPos, y=halfW, z=wakeLen, w=trailRefZ
            std::array<float, 4> weatherWindParams{};      // xy=windXY, zw=unused
        };
        static_assert(sizeof(SnowBlanketBakeCbCpu) == 256u);

        static const char* const kSnowBlanketBakeHlsl = R"(
cbuffer SnowBlanketBakeCB : register(b0)
{
    float4 uCamOriginAndWaterZ;
    float4 uWeatherShelterBounds;
    float4 uWeatherSurfaceParams;
    float4 uWeatherSnowTrailParams;
    float4 uWeatherFlowRainParams;
    float4 uWeatherFrontGeo;
    float4 uWeatherFrontTiming;
    float4 uWeatherWindParams;
};

Texture2D<float>    gShelterDepth : register(t0);
Texture2D<float4>   gSnowTrail    : register(t1);
RWTexture2D<float4> gBakedOut     : register(u0);
SamplerState        sLinearClamp  : register(s0);

static const uint  kBakeR0Cells = 240u;
static const uint  kBakeR1Cells = 256u;
static const uint  kBakeR1OffX  = 255u;
static const float kBakeStep0M  = 0.075f;
static const float kBakeStep1M  = 0.225f;
static const float kBakeSnapM   = 1.125f;

float sbHash21(float2 p)
{
    float3 p3 = frac(float3(p.x, p.y, p.x) * 0.1031f);
    p3 += dot(p3, p3.yzx + 33.33f);
    return frac((p3.x + p3.y) * p3.z);
}

float sbNoise2D(float2 p)
{
    const float2 i = floor(p);
    const float2 f = frac(p);
    const float2 u = f * f * (3.0f - 2.0f * f);
    const float a = sbHash21(i);
    const float b = sbHash21(i + float2(1.0f, 0.0f));
    const float c = sbHash21(i + float2(0.0f, 1.0f));
    const float d = sbHash21(i + float2(1.0f, 1.0f));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float sbLoadZ(int2 c, out bool outOk)
{
    const int2 cc = clamp(c, int2(0, 0), int2(511, 511));
    const float d = gShelterDepth.Load(int3(cc, 0));
    outOk = (d < 0.9990f);
    return uWeatherShelterBounds.z - d * uWeatherShelterBounds.w;
}

float sbBilinZ(float2 texF, out bool outOk, out float outSpread)
{
    const float2 fCoord = texF - 0.5f;
    const int2 i0 = clamp(int2(floor(fCoord)), int2(0, 0), int2(510, 510));
    const float2 fr = saturate(fCoord - float2(i0));
    bool ok00, ok10, ok01, ok11;
    const float z00 = sbLoadZ(i0 + int2(0, 0), ok00);
    const float z10 = sbLoadZ(i0 + int2(1, 0), ok10);
    const float z01 = sbLoadZ(i0 + int2(0, 1), ok01);
    const float z11 = sbLoadZ(i0 + int2(1, 1), ok11);
    outOk = (ok00 && ok10 && ok01 && ok11);
    if (!outOk)
    {
        outSpread = 0.0f;
        return 0.0f;
    }
    const float zMin = min(min(z00, z10), min(z01, z11));
    const float zMax = max(max(z00, z10), max(z01, z11));
    outSpread = zMax - zMin;
    return lerp(lerp(z00, z10, fr.x), lerp(z01, z11, fr.x), fr.y);
}

bool sbSampleShelter(
    float2 worldXY,
    out float outBaseZ,
    out float outDropEdge,
    out float outWallBank,
    out float outOverhangFade,
    out float outSlopeFade)
{
    outBaseZ = 0.0f;
    outDropEdge = 0.0f;
    outWallBank = 0.0f;
    outOverhangFade = 1.0f;
    outSlopeFade = 1.0f;
    if (uWeatherShelterBounds.w <= 1.0f)
    {
        return false;
    }
    const float2 sUv = float2(
        (worldXY.x - uWeatherShelterBounds.x) * (1.0f / 64.0f) + 0.5f,
        0.5f - (worldXY.y - uWeatherShelterBounds.y) * (1.0f / 64.0f));
    if (sUv.x <= 0.008f || sUv.x >= 0.992f || sUv.y <= 0.008f || sUv.y >= 0.992f)
    {
        return false;
    }
    const float2 texF = sUv * 512.0f;
    const int2 iNear = clamp(int2(floor(texF)), int2(1, 1), int2(510, 510));
    const float2 fRel = clamp(texF - (float2(iNear) + 0.5f), float2(-0.5f, -0.5f), float2(0.5f, 0.5f));
    const float3 wx = float3(
        0.5f * (0.5f - fRel.x) * (0.5f - fRel.x),
        0.75f - fRel.x * fRel.x,
        0.5f * (0.5f + fRel.x) * (0.5f + fRel.x));
    const float3 wy = float3(
        0.5f * (0.5f - fRel.y) * (0.5f - fRel.y),
        0.75f - fRel.y * fRel.y,
        0.5f * (0.5f + fRel.y) * (0.5f + fRel.y));
    const float3 dwx = float3(fRel.x - 0.5f, -2.0f * fRel.x, fRel.x + 0.5f);
    const float3 dwy = float3(fRel.y - 0.5f, -2.0f * fRel.y, fRel.y + 0.5f);

    bool okC;
    const float zNear = sbLoadZ(iNear, okC);
    if (!okC)
    {
        return false;
    }

    // C1-continuous 3x3 Quadratic B-Spline height + analytical slope eliminates 12.5cm texel grid creases
    bool allOk3 = true;
    float zMin3 = zNear;
    float zMax3 = zNear;
    float zSpline = 0.0f;
    float dzDxTex = 0.0f;
    float dzDyTex = 0.0f;
    float zXp = zNear, zXn = zNear, zYp = zNear, zYn = zNear;
    [unroll]
    for (int ry = 0; ry < 3; ++ry)
    {
        [unroll]
        for (int rx = 0; rx < 3; ++rx)
        {
            bool okT;
            const float zT = sbLoadZ(iNear + int2(rx - 1, ry - 1), okT);
            if (!okT) { allOk3 = false; }
            zMin3 = min(zMin3, zT);
            zMax3 = max(zMax3, zT);
            zSpline += wy[ry] * wx[rx] * zT;
            dzDxTex += wy[ry] * dwx[rx] * zT;
            dzDyTex += dwy[ry] * wx[rx] * zT;
            if (ry == 1 && rx == 2) { zXp = zT; }
            if (ry == 1 && rx == 0) { zXn = zT; }
            if (ry == 2 && rx == 1) { zYp = zT; }
            if (ry == 0 && rx == 1) { zYn = zT; }
        }
    }

    float zRaw = zNear;
    float slopeTan = 0.0f;
    if (allOk3 && (zMax3 - zMin3) <= 0.48f)
    {
        zRaw = zSpline;
        slopeTan = length(float2(dzDxTex, dzDyTex)) * 8.0f;
    }
    else
    {
        // Only evaluate fallback bilinear filter when 3x3 B-spline straddles a height discontinuity
        bool bilinOk;
        float bilinSpread;
        const float zBilin = sbBilinZ(texF, bilinOk, bilinSpread);
        zRaw = (bilinOk && bilinSpread <= 0.30f) ? zBilin : zNear;
        const float minGradX = min(abs(zXp - zNear), abs(zNear - zXn));
        const float minGradY = min(abs(zYp - zNear), abs(zNear - zYn));
        slopeTan = length(float2(minGradX, minGradY)) * 8.0f;
    }

    // Refined Ground-Continuity Spike Rejection: targets thin vertical trunks, lamp posts, and poles
    // (<= 0.75m wide and > 0.85m above continuous ground) while preserving snow on cars, benches,
    // curbs, planters, and narrow wooden bridges.
    static const int2 kSpikePairs[6] = {
        int2(2, 0), int2(0, 2), int2(2, 2), int2(2, -2), int2(3, 0), int2(0, 3)
    };
    bool wasSpike = false;
    float bestGroundZ = zRaw;
    [unroll]
    for (int pi = 0; pi < 6; ++pi)
    {
        bool okA, okB;
        const float zA = sbLoadZ(iNear + kSpikePairs[pi], okA);
        const float zB = sbLoadZ(iNear - kSpikePairs[pi], okB);
        if (okA && okB && abs(zA - zB) <= 0.45f && (zRaw - max(zA, zB)) > 0.85f)
        {
            const float midZ = 0.5f * (zA + zB);
            if (!wasSpike || midZ < bestGroundZ)
            {
                bestGroundZ = midZ;
                wasSpike = true;
            }
        }
    }
    outBaseZ = wasSpike ? bestGroundZ : zRaw;
    if (outBaseZ <= uCamOriginAndWaterZ.w - 1.50f)
    {
        return false;
    }
    // #15: Feather steep slopes smoothly (0.38..0.92) so snow caps on spheres and curved planters
    // taper cleanly into the surface via hardware Z-buffer instead of terminating in jagged steps.
    outSlopeFade = wasSpike ? 1.0f : (1.0f - smoothstep(0.38f, 0.92f, slopeTan));
    if (!wasSpike)
    {
        // 8-direction circular ring around texF (cardinals + diagonals) eliminates octagonal/sawtooth
        // stair-stepping around round objects (spheres, cylinders, curved planters).
        static const float2 kDropRing[8] = {
            float2( 1.6f,  0.0f), float2(-1.6f,  0.0f), float2( 0.0f,  1.6f), float2( 0.0f, -1.6f),
            float2( 1.15f, 1.15f), float2(-1.15f, 1.15f), float2( 1.15f,-1.15f), float2(-1.15f,-1.15f)
        };
        float minNZ = outBaseZ;
        float maxNZ = outBaseZ;
        [unroll]
        for (int di = 0; di < 8; ++di)
        {
            bool okN;
            const float zN = sbLoadZ(int2(floor(texF + kDropRing[di])), okN);
            const float ez = okN ? zN : (outBaseZ - 2.0f);
            minNZ = min(minNZ, ez);
            maxNZ = max(maxNZ, ez);
        }
        outDropEdge = smoothstep(0.16f, 0.50f, outBaseZ - minNZ);
        // Bank snow gently against low curbs and planters (+0.32..0.95m) that remain watertight via
        // Wall-Intersection Extension; suppress banking near >1.05m cliffs/overhangs where quads cull.
        const float curbMask = 1.0f - smoothstep(0.85f, 1.08f, maxNZ - outBaseZ);
        outWallBank = smoothstep(0.32f, 0.85f, min(maxNZ - outBaseZ, 1.08f)) * 0.45f * curbMask;
    }

    // Smooth Roof-Overhang & Culled-Cliff Skirt Taper:
    // Quads crossing a steep jump (roof overhangs, tall walls, or curved balls/spheres rising above ground)
    // smoothly sink into the ground (-6.5cm) BEFORE the discontinuity so the hardware Z-buffer produces a
    // crisp, continuous intersection curve with zero sawtooth "ripped paper" triangle edges.
    const float2 ohJitter = float2(
        sbNoise2D(worldXY * 1.45f + float2(7.3f, 2.1f)) - 0.5f,
        sbNoise2D(worldXY * 1.45f + float2(-4.1f, 11.7f)) - 0.5f) * 0.65f;
    const float2 baseTexF = texF + ohJitter;
    static const float2 kCliffRing[8] = {
        float2( 1.15f,  0.0f), float2(-1.15f,  0.0f), float2( 0.0f,  1.15f), float2( 0.0f, -1.15f),
        float2( 0.90f,  0.90f), float2(-0.90f,  0.90f), float2( 0.90f, -0.90f), float2(-0.90f, -0.90f)
    };
    float cliffOcc = 0.0f;
    [unroll]
    for (int ci = 0; ci < 8; ++ci)
    {
        bool okC;
        const float zC = sbLoadZ(int2(floor(texF + kCliffRing[ci])), okC);
        if (okC)
        {
            const float rise = zC - outBaseZ;
            const float drop = outBaseZ - zC;
            if (rise > 0.52f)
            {
                const float wRise = smoothstep(0.52f, 1.15f, rise);
                cliffOcc += wRise * ((ci < 4) ? 1.25f : 0.95f);
            }
            else if (drop > 0.42f)
            {
                // On top of a round ball/planter right beside its vertical rim, taper the cap into the ball
                // so the smooth geometry clips the snow cleanly via Z-buffer instead of stair-stepping.
                const float wDrop = smoothstep(0.42f, 0.95f, drop);
                cliffOcc += wDrop * ((ci < 4) ? 1.10f : 0.85f);
            }
        }
    }
    const float cliffSkirtFade = 1.0f - smoothstep(0.04f, 0.24f, cliffOcc * (1.0f / 8.0f));

    static const float2 kOverhangRing[8] = {
        float2( 2.2f,  0.0f), float2(-2.2f,  0.0f), float2( 0.0f,  2.2f), float2( 0.0f, -2.2f),
        float2( 2.8f,  2.8f), float2(-2.8f,  2.8f), float2( 2.8f, -2.8f), float2(-2.8f, -2.8f)
    };
    float overOcc = 0.0f;
    [unroll]
    for (int oi = 0; oi < 8; ++oi)
    {
        bool okO;
        const float zO = sbLoadZ(int2(floor(baseTexF + kOverhangRing[oi])), okO);
        if (okO && (zO > outBaseZ + 1.85f))
        {
            overOcc += (oi < 4) ? 1.15f : 0.85f;
        }
    }
    const float overFrac = overOcc * (1.0f / 8.0f);
    // Gradually slope 3D snow depth down over ~30-45cm approaching tall overhangs/eaves to meet ground snow cleanly.
    const float eaveRampFade = 1.0f - smoothstep(0.10f, 0.52f, overFrac);
    outOverhangFade = cliffSkirtFade * eaveRampFade;
    return true;
}
)" R"(
float sbEvalLiftAt(float2 worldXY, float baseZ, float dropEdge, float wallBank, float overhangFade, float slopeFade)
{
    const float rawSnow = saturate(uWeatherSurfaceParams.y);
    const float snowDepthM = clamp(uWeatherSnowTrailParams.w, 0.0f, 0.30f);
    if (rawSnow <= 0.04f || snowDepthM <= 0.002f || overhangFade <= 0.002f || slopeFade <= 0.002f)
    {
        return -0.065f;
    }
    const float shoreN =
        0.60f * sbNoise2D(worldXY * 0.42f + float2(-8.3f, 4.7f)) +
        0.40f * sbNoise2D(worldXY * 1.35f + float2(3.1f, -9.2f));
    const float aboveWater = (baseZ - uCamOriginAndWaterZ.w) + (shoreN - 0.5f) * 0.22f;
    const float waterFade = smoothstep(0.04f, 0.42f, aboveWater);
    if (waterFade <= 0.002f)
    {
        return -0.065f;
    }
    const uint surfFlags = uint(uWeatherSurfaceParams.w + 0.5f);
    float frontWake = 1.0f;
    if ((surfFlags & 2u) != 0u)
    {
        const float2 d = worldXY - uWeatherFrontGeo.xy;
        const float proj = dot(d, uWeatherFrontGeo.zw);
        const float halfW = max(uWeatherFrontTiming.y, 4.0f);
        const float behindLead = (uWeatherFrontTiming.x + halfW) - proj;
        if (behindLead <= 0.0f)
        {
            return -0.065f;
        }
        const float rampIn = smoothstep(0.0f, max(halfW * 0.75f, 8.0f), behindLead);
        const float trailStart = halfW * 2.0f;
        const float wakeLen = max(uWeatherFrontTiming.z, 90.0f);
        frontWake = rampIn * (1.0f - smoothstep(trailStart, trailStart + wakeLen, behindLead));
    }
    const float horizDist = length(worldXY - uCamOriginAndWaterZ.xy);
    // #15: Feather outer radius softly over 18..27.5m and break up light snow into organic wind-sheltered
    // drifts while letting 3D thickness build promptly alongside texture snow (never burying thin snowdrifts).
    const float distFade = 1.0f - smoothstep(18.0f, 27.5f, horizDist);
    const float slushMix = saturate(uWeatherSurfaceParams.x * 1.15f) * smoothstep(0.02f, 0.35f, rawSnow);
    const float2 wRaw = uWeatherWindParams.xy;
    const float wLen = length(wRaw);
    const float2 wDir = (wLen > 0.15f) ? (wRaw / wLen) : float2(0.766f, 0.643f);
    const float2 wPerp = float2(-wDir.y, wDir.x);
    const float2 pWind = float2(dot(worldXY, wDir) * 0.24f, dot(worldXY, wPerp) * 0.44f);
    const float2x2 rot37 = float2x2(0.7986f, -0.6018f, 0.6018f, 0.7986f);
    const float2x2 rot61 = float2x2(0.4848f, -0.8746f, 0.8746f, 0.4848f);
    const float driftN =
        0.56f * sbNoise2D(pWind + float2(5.1f, -3.7f)) +
        0.30f * sbNoise2D(mul(rot37, worldXY * 0.82f) + float2(-2.3f, 8.9f)) +
        0.14f * sbNoise2D(mul(rot61, worldXY * 2.20f) + float2(11.4f, 2.8f));
    const float driftShape = lerp(0.70f, 1.30f, smoothstep(0.14f, 0.86f, driftN));
    const float edgeSculpt = (1.0f - dropEdge * 0.92f) * (1.0f + wallBank * 0.24f);
    const float effSnow = rawSnow * frontWake;
    const float denseSnow = smoothstep(0.20f, 0.62f, effSnow);
    const float patchLo = lerp(0.42f, 0.02f, denseSnow);
    const float patchHi = lerp(0.72f, 0.22f, denseSnow);
    const float patchCoverage = lerp(smoothstep(patchLo, patchHi, driftN), 1.0f, smoothstep(0.45f, 0.68f, effSnow));

    float comp = 0.0f;
    float rim = 0.0f;
    const uint p5Flags = uint(uWeatherFlowRainParams.w + 0.5f);
    if ((p5Flags & 1u) != 0u && uWeatherSnowTrailParams.z > 1e-6f && uWeatherFlowRainParams.z > 1e-3f)
    {
        const float2 tUv = (worldXY - uWeatherSnowTrailParams.xy) * uWeatherSnowTrailParams.z + 0.5f;
        if (tUv.x > 0.01f && tUv.x < 0.99f && tUv.y > 0.01f && tUv.y < 0.99f)
        {
            const float4 raw = gSnowTrail.SampleLevel(sLinearClamp, tUv, 0.0f);
            const float sigW = raw.r + raw.g;
            if (sigW > 1e-4f)
            {
                const float stampZ = (raw.b / sigW) + uWeatherFrontTiming.w;
                const float zMask = 1.0f - smoothstep(0.45f, 0.92f, abs(baseZ - stampZ));
                const float w = zMask * saturate(uWeatherFlowRainParams.z);
                comp = saturate(raw.r) * w;
                rim = saturate(raw.g) * w;
            }
        }
    }
    const float coverScale = smoothstep(0.06f, 0.48f, effSnow) * patchCoverage * lerp(1.0f, 0.48f, slushMix) * distFade * overhangFade * waterFade * slopeFade;
    const float rawLift = snowDepthM * coverScale * (driftShape * edgeSculpt * (1.0f - 0.94f * comp) + rim * 0.30f * (1.0f - dropEdge * 0.80f));
    return rawLift - smoothstep(0.008f, 0.0f, rawLift) * 0.065f;
}

[numthreads(8, 8, 1)]
void CSWeatherSnowBlanketBake(uint3 tid : SV_DispatchThreadID)
{
    if (tid.x >= 512u || tid.y >= 264u)
    {
        return;
    }

    const float2 snapCenter = floor(uCamOriginAndWaterZ.xy / kBakeSnapM) * kBakeSnapM;
    float2 worldXY = float2(0.0f, 0.0f);
    bool validVertex = false;

    if (tid.x <= kBakeR0Cells && tid.y <= kBakeR0Cells)
    {
        const float2 gridOrig0 = snapCenter - float2(9.0f, 9.0f);
        worldXY = gridOrig0 + float2(float(tid.x), float(tid.y)) * kBakeStep0M;
        validVertex = true;
    }
    else if (tid.x >= kBakeR1OffX && tid.x <= (kBakeR1OffX + kBakeR1Cells) && tid.y <= kBakeR1Cells)
    {
        const uint vx1 = tid.x - kBakeR1OffX;
        const uint vy1 = tid.y;
        // Skip interior Ring 1 hole strictly inside [89..167] (keep border 88 & 168 for neighbor normals)
        if (!(vx1 > 88u && vx1 < 168u && vy1 > 88u && vy1 < 168u))
        {
            const float2 gridOrig1 = snapCenter - float2(28.8f, 28.8f);
            worldXY = gridOrig1 + float2(float(vx1), float(vy1)) * kBakeStep1M;
            validVertex = true;
        }
    }

    if (!validVertex)
    {
        gBakedOut[tid.xy] = float4(-1e6f, -0.065f, -1e6f, 0.0f);
        return;
    }

    float baseZ, dropEdge, wallBank, overhangFade, slopeFade;
    if (!sbSampleShelter(worldXY, baseZ, dropEdge, wallBank, overhangFade, slopeFade))
    {
        gBakedOut[tid.xy] = float4(-1e6f, -0.065f, -1e6f, 0.0f);
        return;
    }
    const float liftM = sbEvalLiftAt(worldXY, baseZ, dropEdge, wallBank, overhangFade, slopeFade);
    gBakedOut[tid.xy] = float4(baseZ, liftM, baseZ + liftM, overhangFade);
}
)";

        void syncSnowBlanketBakeUnifiedSrvLocked(
            FiredodoD3D12NativeCutoverState& st,
            DirectNativeNextGenState& ng,
            U32 frameSlot) noexcept
        {
            ID3D12Device* dev = st.directPresentDevice;
            if (!dev || !st.directPresentSrvMasterHeap || !st.directPresentSrvHeap ||
                st.directPresentSrvDescriptorSize == 0u || !ng.weatherSnowBlanketBakeD3D12)
            {
                return;
            }
            if (ng.lastBoundWeatherSnowBlanketBake == ng.weatherSnowBlanketBakeD3D12 &&
                ng.lastBoundWeatherSnowBlanketBakeHeap == st.directPresentSrvMasterHeap)
            {
                return;
            }

            D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
            srvDesc.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
            srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srvDesc.Texture2D.MostDetailedMip = 0u;
            srvDesc.Texture2D.MipLevels = 1u;

            D3D12_CPU_DESCRIPTOR_HANDLE masterCpu =
                st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
            masterCpu.ptr += static_cast<SIZE_T>(kDirectNativeWeatherSnowBlanketBakeSrvSlot) *
                             st.directPresentSrvDescriptorSize;
            dev->CreateShaderResourceView(ng.weatherSnowBlanketBakeD3D12, &srvDesc, masterCpu);
            firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWeatherSnowBlanketBakeSrvSlot);

            const U32 region = frameSlot % kDirectNativeSrvFrameRegionCount;
            const D3D12_CPU_DESCRIPTOR_HANDLE curSlotCpu = unifiedSvCpuHandle(
                st.directPresentSrvHeap, st.directPresentSrvDescriptorSize,
                region, 0u, kDirectNativeWeatherSnowBlanketBakeSrvSlot);
            dev->CopyDescriptorsSimple(
                1u, curSlotCpu, masterCpu, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

            ng.lastBoundWeatherSnowBlanketBake = ng.weatherSnowBlanketBakeD3D12;
            ng.lastBoundWeatherSnowBlanketBakeHeap = st.directPresentSrvMasterHeap;
        }

        bool ensureDirectNativeWeatherSnowBlanketBakeResourcesLocked(
            FiredodoD3D12NativeCutoverState& st,
            DirectNativeNextGenState& ng) noexcept
        {
            ID3D12Device* dev = st.directPresentDevice;
            if (!dev || ng.weatherSnowBlanketBakeInitFailed)
            {
                return false;
            }
            if (ng.weatherSnowBlanketBakeRootSig && ng.weatherSnowBlanketBakePso &&
                ng.weatherSnowBlanketBakeD3D12 &&
                ng.weatherSnowBlanketBakeCbUpload[0] &&
                ng.weatherSnowBlanketBakeCbUpload[1] &&
                ng.weatherSnowBlanketBakeCbUpload[2])
            {
                return true;
            }

            if (!ng.weatherSnowBlanketBakeD3D12)
            {
                D3D12_HEAP_PROPERTIES defHeap = {};
                defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
                defHeap.CreationNodeMask = 1u;
                defHeap.VisibleNodeMask = 1u;

                D3D12_RESOURCE_DESC desc = {};
                desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
                desc.Width = kSnowBlanketBakeTexW;
                desc.Height = kSnowBlanketBakeTexH;
                desc.DepthOrArraySize = 1u;
                desc.MipLevels = 1u;
                desc.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
                desc.SampleDesc.Count = 1u;
                desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
                desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

                constexpr D3D12_RESOURCE_STATES kInitState =
                    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                if (FAILED(dev->CreateCommittedResource(
                        &defHeap, D3D12_HEAP_FLAG_NONE, &desc,
                        kInitState, nullptr,
                        IID_PPV_ARGS(&ng.weatherSnowBlanketBakeD3D12))) ||
                    !ng.weatherSnowBlanketBakeD3D12)
                {
                    ng.weatherSnowBlanketBakeInitFailed = true;
                    return false;
                }
                (void)ng.weatherSnowBlanketBakeD3D12->SetName(L"Firedodo_WeatherSnowBlanketBake512x264");
            }

            for (U32 i = 0u; i < 3u; ++i)
            {
                if (!ng.weatherSnowBlanketBakeCbUpload[i])
                {
                    D3D12_HEAP_PROPERTIES upHeap = {};
                    upHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
                    upHeap.CreationNodeMask = 1u;
                    upHeap.VisibleNodeMask = 1u;

                    D3D12_RESOURCE_DESC cbDesc = {};
                    cbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                    cbDesc.Width = sizeof(SnowBlanketBakeCbCpu);
                    cbDesc.Height = 1u;
                    cbDesc.DepthOrArraySize = 1u;
                    cbDesc.MipLevels = 1u;
                    cbDesc.Format = DXGI_FORMAT_UNKNOWN;
                    cbDesc.SampleDesc.Count = 1u;
                    cbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                    if (FAILED(dev->CreateCommittedResource(
                            &upHeap, D3D12_HEAP_FLAG_NONE, &cbDesc,
                            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                            IID_PPV_ARGS(&ng.weatherSnowBlanketBakeCbUpload[i]))) ||
                        !ng.weatherSnowBlanketBakeCbUpload[i])
                    {
                        ng.weatherSnowBlanketBakeInitFailed = true;
                        return false;
                    }
                    const D3D12_RANGE readNone{0u, 0u};
                    if (FAILED(ng.weatherSnowBlanketBakeCbUpload[i]->Map(0u, &readNone, &ng.weatherSnowBlanketBakeCbMapped[i])) ||
                        !ng.weatherSnowBlanketBakeCbMapped[i])
                    {
                        ng.weatherSnowBlanketBakeInitFailed = true;
                        return false;
                    }
                }
            }

            if (!ng.weatherSnowBlanketBakeRootSig)
            {
                D3D12_DESCRIPTOR_RANGE srvRange = {};
                srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
                srvRange.NumDescriptors = 2u; // t0 = active shelter, t1 = active snow trail
                srvRange.BaseShaderRegister = 0u;
                srvRange.RegisterSpace = 0u;
                srvRange.OffsetInDescriptorsFromTableStart = 0u;

                D3D12_DESCRIPTOR_RANGE uavRange = {};
                uavRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
                uavRange.NumDescriptors = 1u; // u0 = baked blanket grid
                uavRange.BaseShaderRegister = 0u;
                uavRange.RegisterSpace = 0u;
                uavRange.OffsetInDescriptorsFromTableStart = 0u;

                D3D12_ROOT_PARAMETER params[3] = {};
                params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
                params[0].Descriptor.ShaderRegister = 0u;
                params[0].Descriptor.RegisterSpace = 0u;
                params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                params[1].DescriptorTable.NumDescriptorRanges = 1u;
                params[1].DescriptorTable.pDescriptorRanges = &srvRange;
                params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                params[2].DescriptorTable.NumDescriptorRanges = 1u;
                params[2].DescriptorTable.pDescriptorRanges = &uavRange;
                params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                D3D12_STATIC_SAMPLER_DESC samp = {};
                samp.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
                samp.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                samp.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                samp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                samp.MaxLOD = D3D12_FLOAT32_MAX;
                samp.ShaderRegister = 0u;
                samp.RegisterSpace = 0u;
                samp.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
                rsDesc.NumParameters = 3u;
                rsDesc.pParameters = params;
                rsDesc.NumStaticSamplers = 1u;
                rsDesc.pStaticSamplers = &samp;

                ID3DBlob* sigBlob = nullptr;
                ID3DBlob* errBlob = nullptr;
                const HRESULT serHr = D3D12SerializeRootSignature(
                    &rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
                if (errBlob) errBlob->Release();
                if (FAILED(serHr) || !sigBlob)
                {
                    if (sigBlob) sigBlob->Release();
                    ng.weatherSnowBlanketBakeInitFailed = true;
                    return false;
                }
                const HRESULT rsHr = dev->CreateRootSignature(
                    0u, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(),
                    IID_PPV_ARGS(&ng.weatherSnowBlanketBakeRootSig));
                sigBlob->Release();
                if (FAILED(rsHr) || !ng.weatherSnowBlanketBakeRootSig)
                {
                    ng.weatherSnowBlanketBakeInitFailed = true;
                    return false;
                }
                (void)ng.weatherSnowBlanketBakeRootSig->SetName(L"Firedodo_WeatherSnowBlanketBakeRootSig");
            }

            return ensurePassPipelines(ng.weatherSnowBlanketBakeInitFailed, [&]() noexcept {
                return compileAndCreateSm50ComputePsoLocked(
                    dev, ng.weatherSnowBlanketBakeRootSig, "weather_snow_blanket_bake_cs_v3", kSnowBlanketBakeHlsl,
                    "CSWeatherSnowBlanketBake", ng.weatherSnowBlanketBakePso);
            });
        }
    } // anonymous namespace

    const char* firedodoGetNativeWeatherSnowBlanketBakeHlsl() noexcept
    {
        return kSnowBlanketBakeHlsl;
    }

    bool recordDirectNativeWeatherSnowBlanketBakePassLocked(
        const DirectNativeWeatherSnowBlanketBakeContext& ctx) noexcept
    {
        if (!ctx.cmdList || !ctx.st.directPresentDevice || !ctx.st.directPresentSrvHeap ||
            ctx.st.directPresentSrvDescriptorSize == 0u)
        {
            return false;
        }
        ID3D12Resource* const activeShelter =
            ctx.ng.weatherShelterActiveSrvD3D12 ? ctx.ng.weatherShelterActiveSrvD3D12 : ctx.ng.weatherShelterDepthD3D12;
        if (!ctx.ng.weatherShelterValid || !activeShelter)
        {
            ctx.ng.weatherSnowBlanketBakeValid = false;
            return false;
        }
        if (!ensureDirectNativeWeatherSnowBlanketBakeResourcesLocked(ctx.st, ctx.ng))
        {
            ctx.ng.weatherSnowBlanketBakeValid = false;
            return false;
        }

        ID3D12Device* dev = ctx.st.directPresentDevice;
        const U32 slot = ctx.frameSlot % kDirectNativeSrvFrameRegionCount;

        SnowBlanketBakeCbCpu cb{};
        cb.camOriginAndWaterZ = {
            ctx.camOrigin[0],
            ctx.camOrigin[1],
            ctx.camOrigin[2],
            ctx.frameConsts.localProbeCountAndParams[3]};
        cb.weatherShelterBounds = ctx.frameConsts.weatherShelterBounds;
        cb.weatherSurfaceParams = ctx.frameConsts.weatherSurfaceParams;
        cb.weatherSnowTrailParams = ctx.frameConsts.weatherSnowTrailParams;
        cb.weatherFlowRainParams = ctx.frameConsts.weatherFlowRainParams;
        cb.weatherFrontGeo = ctx.frameConsts.weatherFrontGeo;
        cb.weatherFrontTiming = ctx.frameConsts.weatherFrontTiming;
        cb.weatherWindParams = ctx.frameConsts.weatherWindAndFrontParams;
        std::memcpy(ctx.ng.weatherSnowBlanketBakeCbMapped[slot], &cb, sizeof(cb));

        const U32 bakeBase = kUnifiedPostPassesBase + kUnifiedWeatherSnowBlanketBakeOffset;
        auto cpuAt = [&](U32 localOff) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
            return unifiedSvCpuHandle(
                ctx.st.directPresentSrvHeap, ctx.st.directPresentSrvDescriptorSize,
                slot, bakeBase, localOff);
        };
        auto gpuAt = [&](U32 localOff) noexcept -> D3D12_GPU_DESCRIPTOR_HANDLE {
            return unifiedSvGpuHandle(
                ctx.st.directPresentSrvHeap, ctx.st.directPresentSrvDescriptorSize,
                slot, bakeBase, localOff);
        };

        {
            D3D12_SHADER_RESOURCE_VIEW_DESC shSrv = {};
            shSrv.Format = DXGI_FORMAT_R32_FLOAT;
            shSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            shSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            shSrv.Texture2D.MipLevels = 1u;
            dev->CreateShaderResourceView(activeShelter, &shSrv, cpuAt(0u));
        }
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC trSrv = {};
            trSrv.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
            trSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            trSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            trSrv.Texture2D.MipLevels = 1u;
            ID3D12Resource* const activeTrail =
                (ctx.ng.weatherSnowTrailValid && ctx.ng.lastBoundWeatherSnowTrail != nullptr)
                    ? ctx.ng.lastBoundWeatherSnowTrail
                    : nullptr;
            dev->CreateShaderResourceView(activeTrail, &trSrv, cpuAt(1u));
        }
        {
            D3D12_UNORDERED_ACCESS_VIEW_DESC outUav = {};
            outUav.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
            outUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            dev->CreateUnorderedAccessView(ctx.ng.weatherSnowBlanketBakeD3D12, nullptr, &outUav, cpuAt(2u));
        }

        constexpr D3D12_RESOURCE_STATES kSrvAll =
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        D3D12_RESOURCE_BARRIER toUav = {};
        toUav.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        toUav.Transition.pResource = ctx.ng.weatherSnowBlanketBakeD3D12;
        toUav.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        toUav.Transition.StateBefore = kSrvAll;
        toUav.Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        ctx.cmdList->ResourceBarrier(1u, &toUav);

        ctx.cmdList->SetComputeRootSignature(ctx.ng.weatherSnowBlanketBakeRootSig);
        ctx.cmdList->SetPipelineState(ctx.ng.weatherSnowBlanketBakePso);
        ctx.cmdList->SetComputeRootConstantBufferView(
            0u, ctx.ng.weatherSnowBlanketBakeCbUpload[slot]->GetGPUVirtualAddress());
        ctx.cmdList->SetComputeRootDescriptorTable(1u, gpuAt(0u));
        ctx.cmdList->SetComputeRootDescriptorTable(2u, gpuAt(2u));
        ctx.cmdList->Dispatch((kSnowBlanketBakeTexW + 7u) / 8u, (kSnowBlanketBakeTexH + 7u) / 8u, 1u);

        D3D12_RESOURCE_BARRIER toSrv = toUav;
        toSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        toSrv.Transition.StateAfter = kSrvAll;
        ctx.cmdList->ResourceBarrier(1u, &toSrv);
        ctx.perf.resourceBarrierCalls += 2u;
        ctx.perf.resourceTransitionsCount += 2u;

        syncSnowBlanketBakeUnifiedSrvLocked(ctx.st, ctx.ng, ctx.frameSlot);
        ctx.ng.weatherSnowBlanketBakeValid = true;
        return true;
    }

    void releaseDirectNativeWeatherSnowTrailResourcesLocked(
        DirectNativeNextGenState& ng) noexcept
    {
        auto rel = [](auto*& p) noexcept {
            if (p) { p->Release(); p = nullptr; }
        };
        rel(ng.weatherSnowTrailSimPso);
        rel(ng.weatherSnowTrailRootSig);
        rel(ng.weatherSnowTrailD3D12[0]);
        rel(ng.weatherSnowTrailD3D12[1]);
        rel(ng.weatherSnowBlanketBakePso);
        rel(ng.weatherSnowBlanketBakeRootSig);
        rel(ng.weatherSnowBlanketBakeD3D12);
        for (U32 i = 0u; i < 3u; ++i)
        {
            if (ng.weatherSnowTrailCbUpload[i])
            {
                ng.weatherSnowTrailCbUpload[i]->Unmap(0u, nullptr);
                ng.weatherSnowTrailCbUpload[i]->Release();
                ng.weatherSnowTrailCbUpload[i] = nullptr;
            }
            ng.weatherSnowTrailCbMapped[i] = nullptr;
            if (ng.weatherSnowTrailStampUpload[i])
            {
                ng.weatherSnowTrailStampUpload[i]->Unmap(0u, nullptr);
                ng.weatherSnowTrailStampUpload[i]->Release();
                ng.weatherSnowTrailStampUpload[i] = nullptr;
            }
            ng.weatherSnowTrailStampMapped[i] = nullptr;
            if (ng.weatherSnowBlanketBakeCbUpload[i])
            {
                ng.weatherSnowBlanketBakeCbUpload[i]->Unmap(0u, nullptr);
                ng.weatherSnowBlanketBakeCbUpload[i]->Release();
                ng.weatherSnowBlanketBakeCbUpload[i] = nullptr;
            }
            ng.weatherSnowBlanketBakeCbMapped[i] = nullptr;
        }
        ng.weatherSnowTrailDim = 0u;
        ng.weatherSnowTrailSpanM = 32.0f;
        ng.weatherSnowTrailInitFailed = false;
        ng.weatherSnowTrailValid = false;
        ng.weatherSnowTrailWriteIdx = 0u;
        ng.weatherSnowTrailFrameCount = 0u;
        ng.weatherSnowTrailOriginXY = {0.0f, 0.0f};
        ng.weatherSnowTrailRefZ = 0.0f;
        ng.weatherSnowTrailLastTimeSec = -1.0f;
        ng.weatherSnowTrailLastResetSerial = 0u;
        ng.lastBoundWeatherSnowTrail = nullptr;
        ng.lastBoundWeatherSnowTrailHeap = nullptr;
        ng.weatherSnowBlanketBakeInitFailed = false;
        ng.weatherSnowBlanketBakeValid = false;
        ng.lastBoundWeatherSnowBlanketBake = nullptr;
        ng.lastBoundWeatherSnowBlanketBakeHeap = nullptr;
    }
} // namespace firedodo_d3d12_cutover
