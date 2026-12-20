// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_gpu_budget_pressure.h"

namespace firedodo_gpu
{
enum class NativeRtxBudgetSampleMode { Measured, ReplaceLocal, MissingLocal, Stale };

struct NativeRtxBudgetProbe
{
    NativeRtxBudgetSampleMode sampleMode = NativeRtxBudgetSampleMode::Measured;
    std::uint64_t localBudgetBytes = 0;
    std::uint64_t localUsageBytes = 0;

    BudgetSnapshot measured;
    BudgetSnapshot effective;
    PressureDecision pressure;
    bool evaluated = false;
    bool testInput = false;
    bool suppressed = false;
    bool nativeDxrAdmitted = false;
    bool nativeRrAdmitted = false;
};

// Render-thread test scope. Only the optional-effect guard consumes the
// substitution, so the published DXGI budget and all cache inputs stay real.
NativeRtxBudgetProbe* exchangeNativeRtxBudgetProbeForTest(NativeRtxBudgetProbe* probe) noexcept;
}
