// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/** Admission policy for deferring an active rigged arena's sustained-slack trim. */
#ifndef FIREDODO_RIGGED_ARENA_SLACK_POLICY_INTERNAL_H
#define FIREDODO_RIGGED_ARENA_SLACK_POLICY_INTERNAL_H

#include "firedodo_gpu_budget_pressure.h"

namespace firedodo_gpu
{
inline bool riggedArenaSlackMayDeferShrink(const BudgetSnapshot& snapshot) noexcept
{
    if (!snapshot.attempted || !snapshot.scopeValid || !snapshot.luidKnown ||
        snapshot.backendEpoch == 0u || snapshot.serial == 0u || snapshot.nodeIndex != 0u ||
        !std::isfinite(snapshot.ageSeconds) || snapshot.ageSeconds < 0.0 ||
        snapshot.ageSeconds > TexturePressureController::maxAgeSeconds ||
        !snapshot.local.known || snapshot.local.result < 0)
    {
        return false;
    }

    // Keep materially more room than the texture pressure controller's reserve
    // before passing up the opportunity to reclaim active rigged buffers.
    constexpr std::uint64_t minimumHeadroomBytes = 512ull * 1024ull * 1024ull;
    const auto requiredHeadroom = std::max(minimumHeadroomBytes, snapshot.local.budgetBytes / 5u);
    return snapshot.local.headroom() >= requiredHeadroom;
}
}

#endif
