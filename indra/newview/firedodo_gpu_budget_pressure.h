// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/** Read-only GPU accounting and gradual streamed-texture pressure feedback. */
#ifndef FIREDODO_GPU_BUDGET_PRESSURE_H
#define FIREDODO_GPU_BUDGET_PRESSURE_H

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace firedodo_gpu
{
struct SegmentSnapshot
{
    bool known = false;
    std::int32_t result = -2147483638; // E_PENDING, without a Windows dependency.
    std::uint64_t budgetBytes = 0;
    std::uint64_t usageBytes = 0;
    int overBudget() const { return known ? (usageBytes > budgetBytes ? 1 : 0) : -1; }
    std::uint64_t headroom() const { return known && budgetBytes > usageBytes ? budgetBytes - usageBytes : 0; }
    std::uint64_t excess() const { return known && usageBytes > budgetBytes ? usageBytes - budgetBytes : 0; }
};

// A render-thread copy. The producer owns scope/lifecycle validation; the
// consumer separately checks success, positive LOCAL budget and freshness.
struct BudgetSnapshot
{
    bool attempted = false;
    bool scopeValid = false;
    bool luidKnown = false;
    std::uint64_t backendEpoch = 0;
    std::uint64_t serial = 0;
    std::uint32_t frame = 0;
    std::uint32_t nodeIndex = 0;
    std::uint32_t luidLow = 0;
    std::int32_t luidHigh = 0;
    const char* stage = "unavailable";
    std::int32_t result = -2147483638;
    double ageSeconds = -1;
    double costMilliseconds = 0;
    SegmentSnapshot local;
    SegmentSnapshot nonLocal;
    // R125 (Granskning 3.9): Our own tracked D3D12 upload/readback ring bytes in system RAM
    // (DXGI NonLocal), subtracted before measuring unexpected OS/driver non-local spill.
    std::uint64_t knownUploadRingBytes = 0;
};

struct PressureDecision
{
    bool valid = false;
    bool active = false;
    bool entered = false;
    bool released = false;
    bool newSample = false;
    double pressure = 0;
    double rawPressure = 0;
    std::uint64_t reserveBytes = 0;
    unsigned nearSamples = 0;
    unsigned healthySamples = 0;
    const char* reason = "unavailable";
};

// Separate dimensionless process-pressure feedback. It neither assigns a
// texture-only budget nor adds whole-process usage to tracked texture bytes.
class TexturePressureController
{
public:
    static constexpr double maxAgeSeconds = 6.0;
    static constexpr std::uint64_t maxReserveBytes = 256ull * 1024 * 1024;

    void reset()
    {
        mHaveIdentity = false;
        mEpoch = mSerial = 0;
        mLuidLow = 0;
        mLuidHigh = 0;
        clearContribution();
    }

    PressureDecision update(const BudgetSnapshot& sample, bool fullResolutionOverride = false)
    {
        PressureDecision result;
        const bool wasActive = mActive;
        const char* invalid = fullResolutionOverride ? "full-resolution-override" :
            !sample.scopeValid || !sample.attempted || !sample.backendEpoch || !sample.serial ||
            !sample.luidKnown || sample.nodeIndex != 0 ? "scope-unavailable" :
            !std::isfinite(sample.ageSeconds) || sample.ageSeconds < 0 || sample.ageSeconds > maxAgeSeconds ? "stale-or-invalid-age" :
            !sample.local.known || sample.local.result < 0 ? "local-unavailable" :
            sample.local.budgetBytes == 0 ? "zero-local-budget" : nullptr;
        if (invalid)
        {
            reset();
            result.released = wasActive;
            result.reason = invalid;
            return result;
        }

        if (!mHaveIdentity || mEpoch != sample.backendEpoch ||
            mLuidLow != sample.luidLow || mLuidHigh != sample.luidHigh)
        {
            reset();
            mHaveIdentity = true;
            mEpoch = sample.backendEpoch;
            mLuidLow = sample.luidLow;
            mLuidHigh = sample.luidHigh;
        }
        if (sample.serial < mSerial)
        {
            // Keep the serial high-water mark until a new identity is seen.
            clearContribution();
            result.released = wasActive;
            result.reason = "sample-regressed";
            return result;
        }
        result.valid = true;
        result.newSample = sample.serial != mSerial;
        if (result.newSample)
        {
            mSerial = sample.serial;
            const auto budget = sample.local.budgetBytes;
            static constexpr std::uint64_t kNonLocalSpillAllowanceBytes = 256ull * 1024ull * 1024ull;
            const std::uint64_t effectiveNonLocalUsage =
                (sample.nonLocal.usageBytes > sample.knownUploadRingBytes)
                    ? (sample.nonLocal.usageBytes - sample.knownUploadRingBytes)
                    : 0ull;
            const std::uint64_t nonLocalSpill =
                (sample.nonLocal.known && sample.nonLocal.result >= 0 &&
                 sample.nonLocal.budgetBytes >= kNonLocalSpillAllowanceBytes &&
                 effectiveNonLocalUsage > kNonLocalSpillAllowanceBytes)
                    ? (effectiveNonLocalUsage - kNonLocalSpillAllowanceBytes)
                    : 0ull;
            const auto usage = (sample.local.usageBytes <= UINT64_MAX - nonLocalSpill)
                                   ? (sample.local.usageBytes + nonLocalSpill)
                                   : UINT64_MAX;
            // Small bounded reserve; do not duplicate the legacy20% reserve.
            mReserve = std::min(maxReserveBytes, budget / 20);
            const auto usable = budget - mReserve; // Positive for every positive budget.
            const long double raw = usage >= usable ?
                static_cast<long double>(usage - usable) / usable :
                -static_cast<long double>(usable - usage) / usable;
            mRawPressure = static_cast<double>(raw);
            const bool overAssigned = usage > budget;
            const bool inReserve = raw > 0;
            const bool healthy = usage <= budget && budget - usage >= 2 * mReserve;
            if (overAssigned)
            {
                mActive = true;
                mNear = mHealthy = 0;
            }
            else if (!mActive)
            {
                mHealthy = 0;
                mNear = inReserve ? std::min(mNear + 1, 2u) : 0;
                if (mNear >= 2)
                {
                    mActive = true;
                    mNear = 0;
                }
            }
            else
            {
                mHealthy = healthy ? std::min(mHealthy + 1, 3u) : 0;
                if (mHealthy >= 3)
                {
                    mActive = false;
                    mHealthy = mNear = 0;
                }
            }
            // Zero while holding recovery: legacy recovery requires negative
            // headroom thresholds, so it cannot reload textures prematurely.
            mPressure = mActive ? std::max(0.0, std::min(mRawPressure, 1.0)) : 0.0;
        }
        result.active = mActive;
        result.entered = !wasActive && mActive;
        result.released = wasActive && !mActive;
        result.pressure = mPressure;
        result.rawPressure = mRawPressure;
        result.reserveBytes = mReserve;
        result.nearSamples = mNear;
        result.healthySamples = mHealthy;
        result.reason = mActive ? (mPressure > 0 ? "measured-pressure" : "recovery-hold") :
            (mNear ? "reserve-confirmation" : "healthy");
        return result;
    }

private:
    void clearContribution()
    {
        mActive = false;
        mPressure = mRawPressure = 0;
        mReserve = 0;
        mNear = mHealthy = 0;
    }
    bool mHaveIdentity = false;
    bool mActive = false;
    std::uint64_t mEpoch = 0, mSerial = 0, mReserve = 0;
    std::uint32_t mLuidLow = 0;
    std::int32_t mLuidHigh = 0;
    double mPressure = 0, mRawPressure = 0;
    unsigned mNear = 0, mHealthy = 0;
};

template <typename Bridge>
auto isBridgeD3D12SwapChainActiveImpl(const Bridge* bridge, int)
    -> decltype(bridge->isD3D12SwapChainActive(), bool())
{
    return bridge != nullptr && bridge->isD3D12SwapChainActive();
}

template <typename Bridge>
bool isBridgeD3D12SwapChainActiveImpl(const Bridge*, long)
{
    return false;
}

template <typename Bridge>
bool isBridgeD3D12SwapChainActive(const Bridge* bridge)
{
    return isBridgeD3D12SwapChainActiveImpl(bridge, 0);
}
}

#endif
