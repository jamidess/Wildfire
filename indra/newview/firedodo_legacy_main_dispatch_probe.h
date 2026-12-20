// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef FIREDODO_LEGACY_MAIN_DISPATCH_PROBE_H
#define FIREDODO_LEGACY_MAIN_DISPATCH_PROBE_H

#include <cstdint>

namespace firedodo_legacy_main_dispatch
{
struct Sample
{
    std::uint64_t generation = 0;
    std::uint32_t viewerFrame = 0;
    bool actualWorldEligible = false;
    bool legacyShadowWouldBeEligible = false;
    bool bridgeProbePredicateAdmitted = false;
    std::uint32_t shadowDecisions = 0;
    std::uint32_t nativeShadowSkips = 0;
    std::uint32_t legacyPreparations = 0;
    std::uint32_t legacySunEntries = 0;
    std::uint32_t markerOnlyCalls = 0;
    std::uint32_t legacySunBodies = 0;
    std::uint32_t legacyShadowViews = 0;
    std::uint32_t legacyShadowPoolDraws = 0;
    std::uint32_t legacyCubeDisplays = 0;
    std::uint32_t legacySkyDeferredCalls = 0;
    std::uint32_t skyPublications = 0;
    std::uint32_t windlightPublications = 0;
};

inline thread_local Sample* active = nullptr;
}

#endif
