// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Shared logical payload capacity for one original native probe source face.
#pragma once
#include <cstddef>
#include <cstdint>

namespace firedodo_native
{
struct ProbeSourcePayloadLimits
{
    // The live scheduler admits one queued face and one native job globally.
    // CPU capture/transport may retain several payload copies and native uploads
    // need additional memory. This logical bound is not an RSS or VRAM promise.
    // Per-image texture and unrelated resource limits remain independent.
    static constexpr std::size_t minFaceBytes=64u*1024u*1024u;
    static constexpr std::size_t maxFaceBytes=2048ull*1024ull*1024ull;
    static constexpr bool validFaceBytes(std::size_t bytes) noexcept
    {
        return bytes==minFaceBytes || bytes==minFaceBytes*2 ||
            bytes==minFaceBytes*4 || bytes==minFaceBytes*8 ||
            bytes==minFaceBytes*16 || bytes==maxFaceBytes;
    }
};

// A fresh CPU and adapter-budget observation is required. Integer division
// avoids overflow while reserving four CPU payloads and three GPU payloads.
struct ProbeSourceBudget
{
    std::uint64_t availablePhysicalBytes=0,gpuBudgetBytes=0,gpuCurrentUsageBytes=0;
    bool cpuAvailableKnown=false,gpuBudgetKnown=false,gpuUsageKnown=false;
    std::size_t select() const noexcept
    {
        if(!cpuAvailableKnown || !gpuBudgetKnown || !gpuUsageKnown ||
            !availablePhysicalBytes || !gpuBudgetBytes || gpuCurrentUsageBytes>=gpuBudgetBytes)
            return 0;
        const auto cpuLimit=availablePhysicalBytes/4;
        const auto gpuLimit=(gpuBudgetBytes-gpuCurrentUsageBytes)/3;
        for(std::size_t tier=ProbeSourcePayloadLimits::maxFaceBytes;
            tier>=ProbeSourcePayloadLimits::minFaceBytes;tier/=2)
            if(tier<=cpuLimit && tier<=gpuLimit)return tier;
        return 0;
    }
};
}
