// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Scoped CPU-only process-LOCAL pressure evidence for optional memo retention.
// This is not a texture allocator budget and grants no GPU completion rights.
#pragma once
#include "firedodo_gpu_budget_pressure.h"
#include <cmath>
#include <cstdint>
#include <limits>

namespace firedodo_native
{
class NativeMemoPressurePolicy
{
    firedodo_gpu::TexturePressureController mController;
    firedodo_gpu::PressureDecision mDecision{};
    std::uint64_t mEpoch = 0, mContextUid = 0, mSerial = 0;
    std::uint32_t mLuidLow = 0;
    std::int32_t mLuidHigh = 0;
    double mAge = -1;
    const char* mReason = "unconfigured";
    bool mConfigured = false, mSampleValid = false;
    static bool deviceLoss(std::int32_t result) noexcept
    {
        // Windows SDK winerror.h values; retain portability without Windows.h.
        const auto value = static_cast<std::uint32_t>(result);
        return value == 0x887A0005u || value == 0x887A0006u || value == 0x887A0007u || value == 0x887A0020u;
    }
public:
    void configure(std::uint64_t epoch, std::uint32_t low, std::int32_t high, std::uint64_t contextUid) noexcept
    {
        *this = NativeMemoPressurePolicy{};
        const auto invalid = (std::numeric_limits<std::uint64_t>::max)();
        mConfigured = epoch && epoch != invalid && contextUid && contextUid != invalid;
        mEpoch = epoch; mLuidLow = low; mLuidHigh = high; mContextUid = contextUid;
        mReason = mConfigured ? "unobserved" : "unconfigured";
    }
    bool observe(const firedodo_gpu::BudgetSnapshot& sample) noexcept
    {
        mAge = std::isfinite(sample.ageSeconds) && sample.ageSeconds >= 0 ? sample.ageSeconds : -1;
        const auto invalidSerial = (std::numeric_limits<std::uint64_t>::max)();
        const bool aggregateValid = sample.result >= 0 ||
            (!sample.nonLocal.known && sample.nonLocal.result < 0 && sample.result == sample.nonLocal.result);
        const char* invalid = !mConfigured ? "unconfigured" :
            !sample.attempted || !sample.scopeValid || !sample.luidKnown ? "scope-unavailable" :
            sample.backendEpoch != mEpoch || sample.nodeIndex != 0 ||
                sample.luidLow != mLuidLow || sample.luidHigh != mLuidHigh ? "scope-mismatch" :
            !std::isfinite(sample.ageSeconds) || sample.ageSeconds < 0 ||
                sample.ageSeconds > firedodo_gpu::TexturePressureController::maxAgeSeconds ? "stale-or-invalid-age" :
            !sample.serial || sample.serial == invalidSerial ? "invalid-serial" :
            sample.serial < mSerial ? "sample-regressed" :
            deviceLoss(sample.result) || deviceLoss(sample.local.result) || deviceLoss(sample.nonLocal.result) ? "device-loss-sample" :
            !aggregateValid ? "unrelated-aggregate-failure" :
            !sample.local.known || sample.local.result < 0 ? "local-unavailable" :
            !sample.local.budgetBytes ? "zero-local-budget" : nullptr;
        if (invalid)
        {
            mSampleValid = false; mReason = invalid;
            return false; // Never reset pressure, hysteresis or serial on unknown evidence.
        }
        // A specifically failed NON_LOCAL query does not veto known LOCAL;
        // unrelated aggregate failure and every recognized device loss do.
        // All invalid-controller paths were rejected above before update can reset.
        mDecision = mController.update(sample, false);
        mSampleValid = mDecision.valid;
        if (!mSampleValid) { mReason = "controller-rejected"; return false; }
        mSerial = sample.serial; mReason = mDecision.reason;
        return true;
    }
    bool sampleValid() const noexcept { return mSampleValid; }
    bool active() const noexcept { return mDecision.active; }
    std::uint64_t serial() const noexcept { return mSerial; }
    std::uint64_t contextUid() const noexcept { return mContextUid; }
    double ageSeconds() const noexcept { return mAge; }
    const char* reason() const noexcept { return mReason; }
    const firedodo_gpu::PressureDecision& decision() const noexcept { return mDecision; }
};
}
