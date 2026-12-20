// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef FIREDODO_SKY_GEOMETRY_QUEUE_PROBE_H
#define FIREDODO_SKY_GEOMETRY_QUEUE_PROBE_H

#include <cstdint>

class LLCullResult;

namespace firedodo_sky_geometry_queue
{
struct Sample
{
    bool forceLegacy = false;
    std::uint32_t eligibleDisplays = 0;
    std::uint32_t skippedQueuedBuilds = 0;
    std::uint32_t legacyGeometryCalls = 0;
    std::uint32_t eligibleLatePasses = 0;
    std::uint32_t skippedLateBuilds = 0;
    void* ordinaryLateContext = nullptr;
    void (*prepareOrdinaryLate)(void*, LLCullResult&) = nullptr;
};

inline thread_local Sample* active = nullptr;
}

#endif
