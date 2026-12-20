// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef FIREDODO_STARTUP_SKY_PROBE_H
#define FIREDODO_STARTUP_SKY_PROBE_H

#include <cstdint>

class LLDrawable;

namespace firedodo_startup_sky
{
struct InitProbe
{
    bool forceLegacyRaster = false;
    bool fullCutover = false;
    std::uint32_t invocations = 0;
    std::uint32_t cacheBuilds = 0;
    std::uint32_t directionTiles = 0;
    std::uint32_t rasterTiles = 0;
    std::uint32_t textureCreates = 0;
    std::uint32_t cubeCreates = 0;
};

struct CullProbe
{
    const LLDrawable* sky = nullptr;
    const LLDrawable* windlight = nullptr;
    std::uint32_t viewerFrame = 0;
    std::uint32_t samples = 0;
    std::uint64_t capture = 0;
    bool ordered = false;
};

inline thread_local InitProbe* initProbe = nullptr;
inline thread_local CullProbe* cullProbe = nullptr;
}

#endif
