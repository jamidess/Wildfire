// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * Optional observer for the primary native cubemap in the W21 renderer fixture.
 * Scope to one render thread. Leaves production ownership with existing leases.
 */
#pragma once

#include <array>
#include <cstdint>

struct FiredodoLocalProbePublicationProof
{
    struct Face
    {
        bool bounce = false;
        std::uint32_t face = 0, width = 0, height = 0;
        std::uint64_t frame = 0, camera = 0, submittedFence = 0;
        std::array<float, 3> direction{};
    };
    std::uint64_t requestKey = 0, requestGeneration = 0, requestRegion = 0;
    std::uint64_t requestFrame = 0, previousKey = 0, previousGeneration = 0;
    std::uint64_t publishedKey = 0, publishedGeneration = 0, publishedFrame = 0, producerFence = 0;
    std::array<Face, 12> faces{};
    // These are only compared by identity. The normal publication/frame leases own both resources.
    const void* publishedRadiance = nullptr;
    const void* publishedIrradiance = nullptr;
    std::uint64_t boundRadianceKey = 0, boundRadianceGeneration = 0;
    std::uint64_t boundIrradianceKey = 0, boundIrradianceGeneration = 0;
    std::uint64_t boundFrame = 0, nativeSerial = 0, submissionFence = 0;
    std::uint32_t radianceSlot = 0, irradianceSlot = 0, radianceMips = 0, irradianceMips = 0;
    std::uint32_t submittedDraws = 0;
};

FiredodoLocalProbePublicationProof* firedodoExchangeLocalProbePublicationProofForTest(
    FiredodoLocalProbePublicationProof* proof) noexcept;
