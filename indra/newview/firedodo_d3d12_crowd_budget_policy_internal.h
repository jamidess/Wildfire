// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_crowd_budget_policy_internal.h
 * @brief Round 46 (Gap analysis Rang 1): Closed-loop GPU+CPU crowd budget regulator.
 *
 * Pure policy header (no LL headers) implementing an Unreal ABA-style smoothed pressure regulator
 * with hysteresis and dwell time. Active in generated-LOD mode so dense clubs (40-80+ avatars)
 * smoothly cap full-detail 3D seats when sustained GPU or CPU harvest time exceeds budget, while
 * leaving light/normal scenes at unlimited full 3D (seatCap == 0) and protecting the nearest 20+
 * avatars at all times.
 */

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace firedodo_d3d12_crowd_budget
{
struct CrowdBudgetConfig
{
    double gpuTargetMs = 24.0;          // ~40+ FPS GPU frame ceiling
    double harvestTargetMs = 28.0;      // ~35+ FPS CPU harvest ceiling
    double emaAlpha = 0.08;             // ~12-frame EMA smoothing time constant
    double relaxHysteresis = 0.80;      // must drop below 80% of target before relaxing
    double outlierCapMs = 250.0;        // ignore single-frame compaction/stall outliers
    std::uint32_t confirmOverFrames = 30u;
    std::uint32_t confirmUnderFrames = 180u;
    std::uint32_t minDwellFrames = 90u;
    std::uint32_t stepDownSeats = 4u;
    std::uint32_t stepUpSeats = 2u;
    std::uint32_t minSeatCap = 20u;     // always keep at least 20 nearest neighbors in full 3D
    std::uint32_t maxControlledSeatCap = 48u;
};

struct CrowdBudgetUpdateResult
{
    std::uint32_t seatCap = 0u; // 0 = unlimited 3D; >= minSeatCap = active dynamic 3D seat cap
    bool changed = false;
    double gpuEmaMs = 0.0;
    double harvestEmaMs = 0.0;
    double pressure = 0.0;
};

inline bool parseCrowdBudgetEnabled(const char* raw) noexcept
{
    // Round 47: opt-in only (FIREDODO_D3D12_CROWD_BUDGET=1/on/true). In generated-LOD mode
    // R46 live club testing showed CPU-harvest-triggered impostor downgrading reintroduced white
    // loading crystals, classic Linden fallback bodies, and impostor-bake fenceWait storms on
    // distant avatars while GPU time was only 6-12 ms.
    if (!raw || raw[0] == '\0') return false;
    if ((raw[0] == '1' && raw[1] == '\0') ||
        (raw[0] == 'o' && raw[1] == 'n' && raw[2] == '\0') ||
        (raw[0] == 'O' && raw[1] == 'N' && raw[2] == '\0') ||
        (raw[0] == 't' && raw[1] == 'r' && raw[2] == 'u' && raw[3] == 'e' && raw[4] == '\0') ||
        (raw[0] == 'T' && raw[1] == 'R' && raw[2] == 'U' && raw[3] == 'E' && raw[4] == '\0'))
    {
        return true;
    }
    return false;
}

class CrowdBudgetRegulator
{
public:
    explicit CrowdBudgetRegulator(CrowdBudgetConfig cfg = {}) noexcept
        : mCfg(cfg)
    {
    }

    void reset() noexcept
    {
        mSeatCap = 0u;
        mGpuEmaMs = 0.0;
        mHarvestEmaMs = 0.0;
        mHasSample = false;
        mOverFrames = 0u;
        mUnderFrames = 0u;
        mFramesSinceChange = mCfg.minDwellFrames;
    }

    CrowdBudgetUpdateResult update(
        double gpuMs,
        double harvestMs,
        std::uint32_t activeVisibleAvatars) noexcept
    {
        const bool validGpu = std::isfinite(gpuMs) && gpuMs > 0.0 && gpuMs <= mCfg.outlierCapMs;
        const bool validHarv = std::isfinite(harvestMs) && harvestMs > 0.0 && harvestMs <= mCfg.outlierCapMs;
        if (validGpu || validHarv)
        {
            if (!mHasSample)
            {
                mGpuEmaMs = validGpu ? gpuMs : 0.0;
                mHarvestEmaMs = validHarv ? harvestMs : 0.0;
                mHasSample = true;
            }
            else
            {
                const double a = mCfg.emaAlpha;
                if (validGpu) mGpuEmaMs = (1.0 - a) * mGpuEmaMs + a * gpuMs;
                if (validHarv) mHarvestEmaMs = (1.0 - a) * mHarvestEmaMs + a * harvestMs;
            }
        }

        const double gpuP = (mCfg.gpuTargetMs > 0.0) ? (mGpuEmaMs / mCfg.gpuTargetMs) : 0.0;
        const double harvP = (mCfg.harvestTargetMs > 0.0) ? (mHarvestEmaMs / mCfg.harvestTargetMs) : 0.0;
        const double pressure = std::max(gpuP, harvP);

        if (mFramesSinceChange < mCfg.minDwellFrames)
        {
            ++mFramesSinceChange;
        }

        const bool enoughCrowdToCap = (activeVisibleAvatars > mCfg.minSeatCap);
        const bool overBudget = mHasSample && (pressure > 1.0) && (mSeatCap > 0u || enoughCrowdToCap);
        const bool underBudget = mHasSample && (mSeatCap > 0u) && (pressure < mCfg.relaxHysteresis);

        mOverFrames = overBudget ? (mOverFrames + 1u) : 0u;
        mUnderFrames = underBudget ? (mUnderFrames + 1u) : 0u;

        bool changed = false;
        if (mFramesSinceChange >= mCfg.minDwellFrames)
        {
            if (mOverFrames >= mCfg.confirmOverFrames)
            {
                const std::uint32_t startBase = (mSeatCap == 0u)
                    ? std::clamp(activeVisibleAvatars, mCfg.minSeatCap, mCfg.maxControlledSeatCap)
                    : mSeatCap;
                const std::uint32_t nextCap = (startBase > mCfg.minSeatCap + mCfg.stepDownSeats)
                    ? (startBase - mCfg.stepDownSeats)
                    : mCfg.minSeatCap;
                if (nextCap != mSeatCap)
                {
                    mSeatCap = nextCap;
                    changed = true;
                    mFramesSinceChange = 0u;
                    mOverFrames = 0u;
                    mUnderFrames = 0u;
                }
            }
            else if (mUnderFrames >= mCfg.confirmUnderFrames && mSeatCap > 0u)
            {
                const std::uint32_t releaseThreshold =
                    std::max(mCfg.maxControlledSeatCap, activeVisibleAvatars + mCfg.stepDownSeats);
                const std::uint32_t grown = mSeatCap + mCfg.stepUpSeats;
                const std::uint32_t nextCap = (grown >= releaseThreshold) ? 0u : grown;
                if (nextCap != mSeatCap)
                {
                    mSeatCap = nextCap;
                    changed = true;
                    mFramesSinceChange = 0u;
                    mOverFrames = 0u;
                    mUnderFrames = 0u;
                }
            }
        }

        return CrowdBudgetUpdateResult{mSeatCap, changed, mGpuEmaMs, mHarvestEmaMs, pressure};
    }

    std::uint32_t seatCap() const noexcept { return mSeatCap; }
    double gpuEmaMs() const noexcept { return mGpuEmaMs; }
    double harvestEmaMs() const noexcept { return mHarvestEmaMs; }

private:
    CrowdBudgetConfig mCfg{};
    std::uint32_t mSeatCap = 0u;
    double mGpuEmaMs = 0.0;
    double mHarvestEmaMs = 0.0;
    bool mHasSample = false;
    std::uint32_t mOverFrames = 0u;
    std::uint32_t mUnderFrames = 0u;
    std::uint32_t mFramesSinceChange = 90u;
};
} // namespace firedodo_d3d12_crowd_budget
