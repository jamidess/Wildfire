// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "stdtypes.h"

#include <array>
#include <cstddef>

#if LL_WINDOWS
class LLDrawable;
class LLPipeline;

struct FiredodoDeferredLightSetupProof
{
    static U32 nearbyLightCount(const LLPipeline& pipeline) noexcept;
    static bool nearbyLightFade(const LLPipeline& pipeline, const LLDrawable* drawable, F32& fade) noexcept;

    bool forceLegacy = false;
    bool ordinaryWorld = false;
    bool currentMainWorldProjection = false;
    U32 viewerFrame = 0u;
    U32 nearbyLights = 0u;
    U32 firstCalls = 0u;
    U32 secondCalls = 0u;
    double firstMs = 0.0;
    double secondMs = 0.0;

    enum class PoolLane { AlphaPre, AlphaPost, Materials, Terrain, Water, Avatar, Count };
    bool profilePoolPrerender = false;
    bool forceLegacyPoolPrerender = false;
    std::array<U32, static_cast<std::size_t>(PoolLane::Count)> poolPrerenderCalls{};
    std::array<U32, static_cast<std::size_t>(PoolLane::Count)> poolPrerenderSkipped{};
};
FiredodoDeferredLightSetupProof* firedodoExchangeDeferredLightSetupProofForTest(
    FiredodoDeferredLightSetupProof* proof) noexcept;
#endif
