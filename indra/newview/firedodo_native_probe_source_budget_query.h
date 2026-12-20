// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Host-query admission for one immutable native probe source payload budget.
#pragma once
#include "firedodo_native_probe_source_limits.h"

namespace firedodo_native
{
// Callbacks only observe host memory. A failed/throwing query must not publish
// partial values, even if it wrote its output arguments before failing.
// The independent observations remain useful in a rejected-capture diagnostic.
template<class CpuQuery,class GpuQuery>
ProbeSourceBudget queryProbeSourceBudget(CpuQuery&& cpuQuery,GpuQuery&& gpuQuery) noexcept
{
    ProbeSourceBudget result;
    try
    {
        std::uint64_t available=0;
        if(cpuQuery(available))
        {
            result.availablePhysicalBytes=available;
            result.cpuAvailableKnown=true;
        }
    }
    catch(...) {}
    try
    {
        std::uint64_t budget=0,usage=0;
        if(gpuQuery(budget,usage))
        {
            result.gpuBudgetBytes=budget;result.gpuCurrentUsageBytes=usage;
            result.gpuBudgetKnown=true;result.gpuUsageKnown=true;
        }
    }
    catch(...) {}
    return result;
}
}
