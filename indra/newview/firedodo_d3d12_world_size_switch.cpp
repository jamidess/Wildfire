// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_world_size_switch.cpp
 * @brief Dynamic resolution: gives everything that has the size of the world another size between two pictures.
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_world_size_switch_internal.h"
#include "firedodo_d3d12_kept_surfaces_internal.h"
#include "firedodo_d3d12_nextgen_targets_internal.h"
#include "firedodo_render_bridge.h"
#include "firedodo_d3d12_rtx_shared_internal.h"
#include "firedodo_d3d12_weather_clouds.h"
#include "firedodo_d3d12_world_post_engine_internal.h"

namespace firedodo_d3d12_cutover
{
    namespace
    {
        namespace kept = firedodo_d3d12_kept_surfaces;

        constexpr char kCarryHlsl[] = R"(
cbuffer Sizes : register(b0)
{
    uint2 gNew;
    uint2 gOld;
    uint gHow; // 0 smooth, 1 guided by depth, 2 the nearest point
    uint3 gUnused;
};
Texture2D<float4> gFrom : register(t0);
Texture2D<float> gDepth : register(t1);
RWTexture2D<float4> gTo : register(u0);
SamplerState gLinear : register(s0);

[numthreads(8, 8, 1)]
void CSCarry(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= gNew)) return;
    const float2 uv = (float2(id.xy) + 0.5f) / float2(gNew);
    const int2 nearest = int2(min(uint2(uv * float2(gOld)), gOld - 1u));
    if (gHow == 0u)
    {
        gTo[id.xy] = gFrom.SampleLevel(gLinear, uv, 0.0f);
        return;
    }
    const float4 middle = gFrom.Load(int3(nearest, 0));
    if (gHow == 2u)
    {
        gTo[id.xy] = middle;
        return;
    }
    // Blended only with points of the same thing. The sign of a value and an alpha near zero mark points that hold
    // nothing or something else (sky, a mirror, a point just come into view), so those are never mixed in.
    const float depth = gDepth.Load(int3(nearest, 0));
    const float2 at = uv * float2(gOld) - 0.5f;
    const int2 corner = int2(floor(at));
    const float2 share = at - float2(corner);
    float4 sum = middle * 0.001f;
    float weight = 0.001f;
    [unroll]
    for (uint i = 0u; i < 4u; ++i)
    {
        const int2 offset = int2(int(i & 1u), int(i >> 1u));
        const int2 p = clamp(corner + offset, int2(0, 0), int2(gOld) - 1);
        const float4 value = gFrom.Load(int3(p, 0));
        const float away = abs(gDepth.Load(int3(p, 0)) - depth);
        const bool same = away <= 0.05f * abs(depth) + 0.01f &&
            all((value >= 0.0f) == (middle >= 0.0f)) && (value.a >= 0.05f) == (middle.a >= 0.05f);
        const float w = same ? (offset.x == 0 ? 1.0f - share.x : share.x) * (offset.y == 0 ? 1.0f - share.y : share.y) : 0.0f;
        sum += value * w;
        weight += w;
    }
    gTo[id.xy] = sum / weight;
}
)";

        constexpr char kCarryBitsHlsl[] = R"(
cbuffer Sizes : register(b0)
{
    uint2 gNew;
    uint2 gOld;
    uint4 gUnused;
};
Texture2D<uint4> gFrom : register(t0);
RWTexture2D<uint4> gTo : register(u0);

[numthreads(8, 8, 1)]
void CSCarryBits(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= gNew)) return;
    const uint2 nearest = min((id.xy * 2u + 1u) * gOld / (gNew * 2u), gOld - 1u);
    gTo[id.xy] = gFrom.Load(int3(int2(nearest), 0));
}
)";

        kept::Programs sPrograms;

        // What one filter has gathered. It fills the two surfaces of a pair in turn, and reads the one it filled last.
        struct Memory
        {
            U32* newest = nullptr;                           // the one filled last; null: a single surface, not a pair
            bool* valid = nullptr;
            std::array<ID3D12Resource**, 6> pairs{};
            kept::Carry how = kept::Carry::Smooth;
            ID3D12Resource** guide = nullptr;                // the pair with the depth that goes with them
            D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

            std::array<ID3D12Resource*, 6> old{};
            ID3D12Resource* oldGuide = nullptr;
            U32 was = 0u;
            bool remembered = false;

            void remember() noexcept
            {
                was = newest ? *newest & 1u : 0u;
                remembered = *valid;
                for (auto** pair : pairs) remembered = remembered && (!pair || pair[was]);
                if (!remembered) return;
                for (std::size_t i = 0u; i < pairs.size(); ++i)
                {
                    if (!pairs[i]) continue;
                    old[i] = pairs[i][was];
                    old[i]->AddRef();
                }
                if (guide && guide[was])
                {
                    oldGuide = guide[was];
                    oldGuide->AddRef();
                }
            }

            // The new one that is read next lies where the old one that is not needed any longer was.
            void carryOver() noexcept
            {
                const U32 now = newest ? was ^ 1u : 0u;
                bool made = remembered;
                for (std::size_t i = 0u; i < pairs.size(); ++i) made = made && (!pairs[i] || (pairs[i][now] && pairs[i][now] != old[i]));
                if (!made) return;
                for (std::size_t i = 0u; i < pairs.size(); ++i)
                {
                    if (pairs[i]) kept::store().carry(old[i], pairs[i][now], state, how, oldGuide);
                }
                if (newest) *newest = now;
                *valid = true;
            }

            void letGo() noexcept
            {
                for (auto*& surface : old)
                {
                    if (surface) surface->Release();
                    surface = nullptr;
                }
                if (oldGuide) oldGuide->Release();
                oldGuide = nullptr;
            }
        };

        // Views are written again when the surface behind them is another one. A new surface can get the address of one
        // that is gone, so an address from before the change must not be compared with.
        void forgetWrittenViews() noexcept
        {
            auto& ng = nextGenState();
            auto& master = masterSrvCacheState();
            master.lastBoundWaterSceneDepth = nullptr;
            master.lastBoundWaterOpaqueShoreDepth = nullptr;
            master.lastBoundWaterTargetsHeap = nullptr;
            master.lastBoundPlanarMirrorHeap = nullptr;
            master.lastBoundGtaoTargetsHeap = nullptr;
            master.nextGenBoundDepthSrvRes = nullptr;
            ng.lastBoundScreenShadowMask = nullptr;
            ng.lastBoundWeatherVolClouds = nullptr;
            ng.boundResolveWorldDepthTex.fill(nullptr);
            ng.indirectBoundHiZPyramid = nullptr;
            for (U32 i = 0u; i < 3u; ++i)
            {
                ng.wboitBoundSrvAccumTex[i] = nullptr;
                ng.wboitBoundSrvRevealTex[i] = nullptr;
            }
            nativeWorldPostEngine().invalidateSceneSrvs();
        }

        // Every group of surfaces that is there gets the new size. What cannot be made is tried again by the pass that
        // needs it, as always. The planar mirror and the surfaces in the shared pool get their size later in the picture.
        void remakeSurfaces(FiredodoD3D12NativeCutoverState& st, U32 w, U32 h, U32 slot) noexcept
        {
            auto& ng = nextGenState();
            if (ng.directPresentVelocityD3D12) (void)ensureDirectNativeNextGenTargetsLocked(st, w, h, 0u);
            if (ng.waterPreAlphaHdrD3D12) (void)ensureDirectNativeWave2BWaterTargetsLocked(st, w, h, ng.waterPreAlphaFormat);
            if (ng.alphaOpticalDepthD3D12) (void)ensureDirectNativePhase2TargetsReadyLocked(st, w, h, ng.rasterDiffAmbD3D12 != nullptr);
            if (ng.ppllHeadTexD3D12) (void)ensureDirectNativePpllOitReadyLocked(st, w, h, slot);
            if (ng.directPresentPreAlphaHdrD3D12) (void)ensureDirectNativeDlssReactiveMaskTargetsLocked(st, w, h);
            if (ng.rrDiffuseAlbedoD3D12) (void)ensureDirectNativeRrGuideTargetsLocked(st, w, h);
            if (ng.vrsShadingRateD3D12) (void)ensureDirectNativeVrsTargetsLocked(st, w, h);
            if (ng.ssgiPrevHdrD3D12) (void)ensureDirectNativeSsgiTargetsLocked(st, w, h);
            if (ng.ssrHistoryD3D12[0]) (void)ensureDirectNativeSsrTargetsLocked(st, w, h);
            if (ng.screenShadowMaskTex) (void)ensureDirectNativeScreenShadowTargetsLocked(st, w, h);
            if (ng.weatherVolCloudsHistoryD3D12[0]) (void)ensureDirectNativeWeatherVolCloudsResourcesLocked(st, ng, w, h);
            if (ng.dxrDenoiseHistoryD3D12[0])
            {
                const bool fallback = ng.dlssRrFallbackToHandDenoise; // the maker starts over with it
                (void)ensureDirectNativeDxrDenoiseReadyLocked(st, w, h);
                ng.dlssRrFallbackToHandDenoise = fallback;
            }
            if (ng.dxrRestirHistoryD3D12[0]) (void)ensureDirectNativeDxrRestirDenoiseReadyLocked(st, w, h);
        }
    }

    bool prepareWorldSizeSwitchLocked(ID3D12Device* dev) noexcept
    {
        return createNativeComputeRootSigLocked(dev, 8u, 2u, 1u, true, sPrograms.rootSignature) &&
            compileAndCreateNativeComputePsoLocked(
                dev, sPrograms.rootSignature, "native_world_size_carry_cs_v1", kCarryHlsl, "CSCarry", sPrograms.carry) &&
            compileAndCreateNativeComputePsoLocked(
                dev, sPrograms.rootSignature, "native_world_size_carry_bits_cs_v1", kCarryBitsHlsl, "CSCarryBits", sPrograms.carryBits);
    }

    void beginWorldSizeSwitchLocked(U32 renderW, U32 renderH) noexcept
    {
        kept::store().setSize(renderW, renderH);
        kept::store().beginTogether();
    }

    bool finishWorldSizeSwitchLocked(FiredodoD3D12NativeCutoverState& st, U32 renderW, U32 renderH, U32 slot) noexcept
    {
        auto& ng = nextGenState();
        auto& store = kept::store();
        if (!store.together()) return false;

        bool denoiseDepthValid = ng.dxrDenoiseHistoryValid || ng.dxrRestirDenoiseHistoryValid;
        constexpr D3D12_RESOURCE_STATES kReadBoth =
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        std::array<Memory, 8> memories{{
            {&ng.ssgiHistoryPingPongIdx, &ng.ssgiHistoryValid, {ng.ssgiHistoryD3D12}},
            {nullptr, &ng.ssgiPrevHdrValid, {&ng.ssgiPrevHdrD3D12}},
            {&ng.ssrHistoryPingPongIdx, &ng.ssrHistoryValid, {ng.ssrHistoryD3D12}},
            {&ng.weatherVolCloudsPingPongIdx, &ng.weatherVolCloudsHistoryValid, {ng.weatherVolCloudsHistoryD3D12.data()},
             kept::Carry::Smooth, nullptr, kReadBoth},
            {&ng.dxrDenoisePingPongIdx, &ng.dxrDenoiseHistoryValid,
             {ng.dxrDenoiseHistoryD3D12, ng.dxrSpecFastHistD3D12, ng.dxrSpecMomentsD3D12,
              ng.dxrDiffHistoryD3D12, ng.dxrDiffFastHistD3D12, ng.dxrDiffMomentsD3D12},
             kept::Carry::Guided, ng.dxrDenoiseLinDepthD3D12},
            {&ng.dxrDenoisePingPongIdx, &ng.dxrRestirDenoiseHistoryValid,
             {ng.dxrRestirHistoryD3D12, ng.dxrRestirFastHistD3D12, ng.dxrRestirMomentsD3D12},
             kept::Carry::Guided, ng.dxrDenoiseLinDepthD3D12},
            {&ng.dxrDenoisePingPongIdx, &denoiseDepthValid, {ng.dxrDenoiseLinDepthD3D12}, kept::Carry::Nearest},
            {&ng.screenShadowLinDepthPingPongIdx, &ng.screenShadowLinDepthValid, {ng.screenShadowLinDepthTex}, kept::Carry::Nearest},
        }};
        for (auto& memory : memories) memory.remember();
        ID3D12Resource* const shadowDepth = memories.back().old[0]; // goes with the traced sun shadow

        forgetWrittenViews();
        remakeSurfaces(st, renderW, renderH, slot);
        for (auto& memory : memories) memory.carryOver();
        FiredodoRenderBridge::getInstance().followWorldSize(renderW, renderH, shadowDepth);

        const bool ready = store.finishTogether(sPrograms);
        if (!store.carriedAll())
        {
            for (auto& memory : memories) *memory.valid = false;
            firedodoResetDxrRestirHistoryForSnapshot(); // ray tracing starts over with its own
        }
        for (auto& memory : memories) memory.letGo();
        return ready;
    }

    void releaseWorldSizeSwitchLocked() noexcept
    {
        kept::store().end();
        if (sPrograms.carry) sPrograms.carry->Release();
        if (sPrograms.carryBits) sPrograms.carryBits->Release();
        if (sPrograms.rootSignature) sPrograms.rootSignature->Release();
        sPrograms = {};
    }
}
