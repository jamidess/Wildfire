// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
/**
 * @file firedodo_d3d12_split_crowd_regulator_internal.h
 * @brief Round 129 (Step 4): Decoupled CPU/GPU Crowd Regulator with importance-weighted
 *        animation/skin cadence (CPU lever) and 3D seat cap + proxy LOD bias (GPU lever).
 *
 * Pure C++20 header (zero LL headers) behind A/B flag:
 *   FIREDODO_D3D12_SPLIT_CROWD_REGULATOR  (R145: default ON = 1; set =0/false/off to disable)
 *
 * Design invariant (verified from R122 club forensics):
 *   - CPU spikes in 2bAv MUST NOT evict near 3D avatars when the GPU has headroom.
 *     Instead, the CPU controller tightens animation/skinning cadence (Unreal ABA/URO
 *     style) on low-importance / distant avatars while protecting self, zoomed focus,
 *     and close neighbors.
 *   - GPU pressure independently steps down the 3D seat cap and shifts the Animated
 *     Proxy LOD screen-height bias with EMA smoothing, hysteresis, and dwell time.
 */

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace firedodo_d3d12_split_crowd_regulator
{
    inline bool parseEnvBoolDefaultTrue(const char* envName) noexcept
    {
#if defined(_MSC_VER)
        char* raw = nullptr;
        std::size_t len = 0u;
        bool on = true;
        if (_dupenv_s(&raw, &len, envName) == 0 && raw != nullptr)
        {
            const bool off = (raw[0] == '0' && raw[1] == '\0') ||
                             _stricmp(raw, "false") == 0 ||
                             _stricmp(raw, "off") == 0;
            on = !off;
            std::free(raw);
        }
        return on;
#else
        const char* raw = std::getenv(envName);
        if (!raw || raw[0] == '\0') return true;
        return !((raw[0] == '0' && raw[1] == '\0') ||
                 std::strcmp(raw, "false") == 0 ||
                 std::strcmp(raw, "off") == 0);
#endif
    }

    inline bool splitCrowdRegulatorEnvEnabled() noexcept
    {
        static const bool sEnabled = parseEnvBoolDefaultTrue("FIREDODO_D3D12_SPLIT_CROWD_REGULATOR");
        return sEnabled;
    }

    struct SplitCrowdRegulatorConfig
    {
        // Shared EMA & outlier protection
        double emaAlpha = 0.08;
        double outlierCapMs = 250.0;

        // Independent GPU controller (controls 3D seat cap + proxy LOD bias ONLY)
        double gpuTargetMs = 14.5;          // ~69 FPS GPU ceiling on RTX 4080
        double gpuRelaxRatio = 0.80;        // relax below 11.6 ms GPU
        std::uint32_t gpuConfirmOverFrames = 30u;
        std::uint32_t gpuConfirmUnderFrames = 180u;
        std::uint32_t gpuMinDwellFrames = 90u;
        std::uint32_t gpuMinSeatCap = 8u;
        std::uint32_t gpuMaxSeatCap = 14u;  // R133: 14 full-3D + rest live Animated 3D Proxies maximizes club CPU FPS!
        std::uint32_t gpuStepDownSeats = 2u;
        std::uint32_t gpuStepUpSeats = 2u;

        // Independent CPU controller (controls skin/animation cadence; only nudges 3D seats
        // down to cpuOverflowSeatFloor=10 if sustained 2bAv exceeds cpuOverflowTargetMs even at max cadence)
        double cpuAvatarHarvestTargetMs = 11.0;
        double cpuOverflowTargetMs = 15.0;
        double cpuRelaxRatio = 0.78;        // relax below ~8.6 ms 2bAv
        std::uint32_t cpuConfirmOverFrames = 30u;
        std::uint32_t cpuConfirmUnderFrames = 150u;
        std::uint32_t cpuMinDwellFrames = 60u;
        std::uint8_t  cpuMaxCadenceLevel = 3u;
        std::uint32_t cpuOverflowSeatFloor = 10u;
        std::uint32_t cpuOverflowConfirmOverFrames = 30u;
        std::uint32_t cpuOverflowConfirmUnderFrames = 90u;
        std::uint32_t cpuOverflowMinDwellFrames = 120u;
    };

    struct SplitCrowdRegulatorDecision
    {
        std::uint32_t gpuSeatCap = 14u;      // Effective 3D full-detail seat cap
        std::uint8_t  gpuProxyLodBias = 0u;  // 0 = normal, 1 = stricter, 2 = aggressive
        std::uint8_t  cpuCadenceLevel = 0u;  // 0 = normal, 1..3 = progressively tighter distant cadence
        bool          gpuChanged = false;
        bool          cpuChanged = false;
        double        gpuEmaMs = 0.0;
        double        cpuEmaMs = 0.0;
        double        gpuPressure = 0.0;
        double        cpuPressure = 0.0;
    };

    struct SplitCrowdRegulatorTelemetry
    {
        std::atomic<std::uint32_t> gpuSeatCap{14u};
        std::atomic<std::uint32_t> gpuProxyLodBias{0u};
        std::atomic<std::uint32_t> cpuCadenceLevel{0u};
        std::atomic<std::uint64_t> gpuStepDowns{0u};
        std::atomic<std::uint64_t> gpuStepUps{0u};
        std::atomic<std::uint64_t> cpuLevelUps{0u};
        std::atomic<std::uint64_t> cpuLevelDowns{0u};
    };

    inline SplitCrowdRegulatorTelemetry& splitCrowdRegulatorTelemetry() noexcept
    {
        static SplitCrowdRegulatorTelemetry sTel;
        return sTel;
    }

    // Computes an importance weight in [0..10+] prioritizing large screen-height avatars
    // and avatars near the camera center (zoom/conversation target) over peripheral/tiny crowds.
    constexpr float computeAvatarImportanceWeight(
        float screenHeightPx,
        float camCenterDot,
        bool isSelf,
        bool isFriendOrFocus = false) noexcept
    {
        if (isSelf)
        {
            return 100.0f;
        }
        const float heightTerm = (screenHeightPx > 0.0f) ? (screenHeightPx / 180.0f) : 0.0f;
        const float centerBoost = (camCenterDot >= 0.96f)
            ? 1.85f
            : ((camCenterDot >= 0.85f) ? 1.25f : 0.85f);
        const float socialBoost = isFriendOrFocus ? 1.50f : 1.0f;
        return heightTerm * centerBoost * socialBoost;
    }

    // Scales effective screen height before proxy LOD tier selection based on GPU LOD bias.
    // Close-up large proxies (>= 420 px screen height) stay above the High-tier threshold (280 px)
    // so an avatar right in front of the camera never drops to coarse sloppy Medium/Low tiers.
    inline constexpr float kProxyLodBiasCloseProtectScreenHeightPx = 420.0f;
    inline constexpr float kProxyLodBiasCloseProtectFloorPx = 285.0f;

    constexpr float applyProxyLodBiasToScreenHeight(
        float screenHeightPx,
        std::uint8_t gpuProxyLodBias) noexcept
    {
        if (gpuProxyLodBias == 0u) return screenHeightPx;
        const float scaled = (gpuProxyLodBias == 1u)
            ? (screenHeightPx * 0.74f)
            : (screenHeightPx * 0.56f);
        if (screenHeightPx >= kProxyLodBiasCloseProtectScreenHeightPx &&
            scaled < kProxyLodBiasCloseProtectFloorPx)
        {
            return kProxyLodBiasCloseProtectFloorPx;
        }
        return scaled;
    }

    // Applies the CPU controller's cadence pressure level without ever penalizing self,
    // high-importance zoomed targets, or near close-up avatars.
    constexpr std::uint32_t applyCpuCadencePressure(
        std::uint32_t baseCadence,
        std::uint8_t cpuCadenceLevel,
        float screenHeightPx,
        float camCenterDot,
        bool isSelf,
        bool isNear3D,
        bool isAnimatedProxy) noexcept
    {
        const std::uint32_t clampedBase = (baseCadence < 1u) ? 1u : baseCadence;
        if (isSelf || cpuCadenceLevel == 0u)
        {
            return clampedBase;
        }
        // Protect zoomed-in / center-of-screen conversation focus targets completely
        const float importance = computeAvatarImportanceWeight(screenHeightPx, camCenterDot, false, false);
        if (importance >= 2.8f || screenHeightPx >= 420.0f)
        {
            return clampedBase;
        }
        // Near 3D avatars only mildly step down at strong CPU pressure (level 3) and never past cadence 2
        if (isNear3D && !isAnimatedProxy)
        {
            if (cpuCadenceLevel >= 3u && importance < 1.5f)
            {
                return (clampedBase < 2u) ? 2u : clampedBase;
            }
            return clampedBase;
        }
        // Distant/mid avatars and animated proxies absorb CPU pressure via smooth URO/ABA cadence stepping
        std::uint32_t factor = 1u;
        if (cpuCadenceLevel == 1u)
        {
            factor = (screenHeightPx < 160.0f) ? 2u : 1u;
        }
        else if (cpuCadenceLevel == 2u)
        {
            factor = (screenHeightPx < 240.0f) ? 2u : 1u;
            if (screenHeightPx < 96.0f) factor = 4u;
        }
        else // level >= 3
        {
            factor = (screenHeightPx < 120.0f) ? 4u : 2u;
        }
        const std::uint32_t scaled = clampedBase * factor;
        const std::uint32_t cap = isAnimatedProxy
            ? ((screenHeightPx >= 180.0f) ? 4u : 8u)
            : 8u;
        return (scaled > cap) ? cap : scaled;
    }

    class SplitCrowdRegulator
    {
    public:
        explicit SplitCrowdRegulator(SplitCrowdRegulatorConfig cfg = {}) noexcept
            : mCfg(cfg)
            , mGpuSeatCap(cfg.gpuMaxSeatCap)
            , mGpuFramesSinceChange(cfg.gpuMinDwellFrames)
            , mCpuFramesSinceChange(cfg.cpuMinDwellFrames)
            , mCpuOverflowFramesSinceChange(cfg.cpuOverflowMinDwellFrames)
        {
        }

        void setSeatBounds(
            std::uint32_t minCap,
            std::uint32_t maxCap,
            std::uint32_t cpuOverflowFloor) noexcept
        {
            const std::uint32_t safeMax = (maxCap < 1u) ? 1u : maxCap;
            const std::uint32_t safeMin = (minCap > safeMax) ? safeMax : ((minCap < 1u) ? 1u : minCap);
            const std::uint32_t safeFloor = (cpuOverflowFloor > safeMax) ? safeMax : cpuOverflowFloor;
            const bool maxIncreased = (safeMax > mCfg.gpuMaxSeatCap);
            const bool atPrevMax = (mGpuSeatCap >= mCfg.gpuMaxSeatCap);
            mCfg.gpuMinSeatCap = safeMin;
            mCfg.gpuMaxSeatCap = safeMax;
            mCfg.cpuOverflowSeatFloor = safeFloor;
            if (maxIncreased && atPrevMax && mGpuProxyLodBias == 0u)
            {
                mGpuSeatCap = safeMax;
            }
            else if (mGpuSeatCap > safeMax)
            {
                mGpuSeatCap = safeMax;
            }
            else if (mGpuSeatCap < safeMin)
            {
                mGpuSeatCap = safeMin;
            }
        }

        void reset() noexcept
        {
            mGpuSeatCap = mCfg.gpuMaxSeatCap;
            mGpuProxyLodBias = 0u;
            mCpuCadenceLevel = 0u;
            mCpuOverflowActive = false;
            mGpuEmaMs = 0.0;
            mCpuEmaMs = 0.0;
            mHasGpuSample = false;
            mHasCpuSample = false;
            mGpuOverFrames = 0u;
            mGpuUnderFrames = 0u;
            mCpuOverFrames = 0u;
            mCpuUnderFrames = 0u;
            mCpuOverflowOverFrames = 0u;
            mCpuOverflowUnderFrames = 0u;
            mGpuFramesSinceChange = mCfg.gpuMinDwellFrames;
            mCpuFramesSinceChange = mCfg.cpuMinDwellFrames;
            mCpuOverflowFramesSinceChange = mCfg.cpuOverflowMinDwellFrames;
        }

        SplitCrowdRegulatorDecision update(
            double gpuTotalMs,
            double cpuAvatarHarvestMs,
            std::uint32_t visibleAvatars) noexcept
        {
            // 1. Independent GPU EMA + Seat Cap / Proxy LOD Bias controller
            const bool validGpu =
                std::isfinite(gpuTotalMs) && gpuTotalMs > 0.0 && gpuTotalMs <= mCfg.outlierCapMs;
            if (validGpu)
            {
                mGpuEmaMs = mHasGpuSample
                    ? ((1.0 - mCfg.emaAlpha) * mGpuEmaMs + mCfg.emaAlpha * gpuTotalMs)
                    : gpuTotalMs;
                mHasGpuSample = true;
            }
            const double gpuP = (mCfg.gpuTargetMs > 0.0) ? (mGpuEmaMs / mCfg.gpuTargetMs) : 0.0;

            if (mGpuFramesSinceChange < mCfg.gpuMinDwellFrames)
            {
                ++mGpuFramesSinceChange;
            }
            const bool gpuOver = mHasGpuSample && (gpuP > 1.0) && (visibleAvatars > mCfg.gpuMinSeatCap);
            const bool gpuUnder = mHasGpuSample && (gpuP < mCfg.gpuRelaxRatio) &&
                (mGpuSeatCap < mCfg.gpuMaxSeatCap || mGpuProxyLodBias > 0u);
            mGpuOverFrames = gpuOver ? (mGpuOverFrames + 1u) : 0u;
            mGpuUnderFrames = gpuUnder ? (mGpuUnderFrames + 1u) : 0u;

            bool gpuChanged = false;
            if (mGpuFramesSinceChange >= mCfg.gpuMinDwellFrames)
            {
                if (mGpuOverFrames >= mCfg.gpuConfirmOverFrames)
                {
                    const std::uint32_t oldCap = mGpuSeatCap;
                    const std::uint8_t oldBias = mGpuProxyLodBias;
                    // First step down 3D seat cap; once below midpoint, also step up proxy LOD bias.
                    if (mGpuSeatCap > mCfg.gpuMinSeatCap)
                    {
                        const std::uint32_t startBase = std::min(mGpuSeatCap, std::max(mCfg.gpuMinSeatCap, visibleAvatars));
                        mGpuSeatCap = (startBase > mCfg.gpuMinSeatCap + mCfg.gpuStepDownSeats)
                            ? (startBase - mCfg.gpuStepDownSeats)
                            : mCfg.gpuMinSeatCap;
                    }
                    const std::uint32_t midCap = (mCfg.gpuMinSeatCap + mCfg.gpuMaxSeatCap) / 2u;
                    if (mGpuSeatCap <= midCap && mGpuProxyLodBias < 2u)
                    {
                        if (mGpuSeatCap <= mCfg.gpuMinSeatCap + mCfg.gpuStepDownSeats)
                        {
                            mGpuProxyLodBias = 2u;
                        }
                        else if (mGpuProxyLodBias == 0u)
                        {
                            mGpuProxyLodBias = 1u;
                        }
                    }
                    if (mGpuSeatCap != oldCap || mGpuProxyLodBias != oldBias)
                    {
                        gpuChanged = true;
                        mGpuFramesSinceChange = 0u;
                        mGpuOverFrames = 0u;
                        mGpuUnderFrames = 0u;
                    }
                }
                else if (mGpuUnderFrames >= mCfg.gpuConfirmUnderFrames)
                {
                    const std::uint32_t oldCap = mGpuSeatCap;
                    const std::uint8_t oldBias = mGpuProxyLodBias;
                    // Relax proxy LOD bias first, then gradually restore 3D seat cap
                    if (mGpuProxyLodBias > 0u)
                    {
                        --mGpuProxyLodBias;
                    }
                    else if (mGpuSeatCap < mCfg.gpuMaxSeatCap)
                    {
                        mGpuSeatCap = std::min(mCfg.gpuMaxSeatCap, mGpuSeatCap + mCfg.gpuStepUpSeats);
                    }
                    if (mGpuSeatCap != oldCap || mGpuProxyLodBias != oldBias)
                    {
                        gpuChanged = true;
                        mGpuFramesSinceChange = 0u;
                        mGpuOverFrames = 0u;
                        mGpuUnderFrames = 0u;
                    }
                }
            }

            // 2. Independent CPU EMA + Animation/Skinning Cadence controller (NEVER touches mGpuSeatCap!)
            const bool validCpu =
                std::isfinite(cpuAvatarHarvestMs) && cpuAvatarHarvestMs > 0.0 &&
                cpuAvatarHarvestMs <= mCfg.outlierCapMs;
            if (validCpu)
            {
                mCpuEmaMs = mHasCpuSample
                    ? ((1.0 - mCfg.emaAlpha) * mCpuEmaMs + mCfg.emaAlpha * cpuAvatarHarvestMs)
                    : cpuAvatarHarvestMs;
                mHasCpuSample = true;
            }
            const double cpuP =
                (mCfg.cpuAvatarHarvestTargetMs > 0.0) ? (mCpuEmaMs / mCfg.cpuAvatarHarvestTargetMs) : 0.0;

            if (mCpuFramesSinceChange < mCfg.cpuMinDwellFrames)
            {
                ++mCpuFramesSinceChange;
            }
            const bool cpuOver = mHasCpuSample && (cpuP > 1.0) && (mCpuCadenceLevel < mCfg.cpuMaxCadenceLevel);
            const bool cpuUnder = mHasCpuSample && (cpuP < mCfg.cpuRelaxRatio) && (mCpuCadenceLevel > 0u);
            mCpuOverFrames = cpuOver ? (mCpuOverFrames + 1u) : 0u;
            mCpuUnderFrames = cpuUnder ? (mCpuUnderFrames + 1u) : 0u;

            bool cpuChanged = false;
            if (mCpuFramesSinceChange >= mCfg.cpuMinDwellFrames)
            {
                if (mCpuOverFrames >= mCfg.cpuConfirmOverFrames && mCpuCadenceLevel < mCfg.cpuMaxCadenceLevel)
                {
                    ++mCpuCadenceLevel;
                    cpuChanged = true;
                    mCpuFramesSinceChange = 0u;
                    mCpuOverFrames = 0u;
                    mCpuUnderFrames = 0u;
                }
                else if (mCpuUnderFrames >= mCfg.cpuConfirmUnderFrames && mCpuCadenceLevel > 0u)
                {
                    --mCpuCadenceLevel;
                    cpuChanged = true;
                    mCpuFramesSinceChange = 0u;
                    mCpuOverFrames = 0u;
                    mCpuUnderFrames = 0u;
                }
            }

            if (mCpuOverflowFramesSinceChange < mCfg.cpuOverflowMinDwellFrames)
            {
                ++mCpuOverflowFramesSinceChange;
            }
            const bool overflowWantEnter =
                mCpuCadenceLevel >= mCfg.cpuMaxCadenceLevel &&
                mHasCpuSample &&
                mCpuEmaMs > mCfg.cpuOverflowTargetMs &&
                mCfg.cpuOverflowSeatFloor > 0u;
            const bool overflowWantExit =
                mCpuCadenceLevel < mCfg.cpuMaxCadenceLevel ||
                !mHasCpuSample ||
                mCpuEmaMs < (mCfg.cpuOverflowTargetMs * 0.85);
            mCpuOverflowOverFrames = (!mCpuOverflowActive && overflowWantEnter) ? (mCpuOverflowOverFrames + 1u) : 0u;
            mCpuOverflowUnderFrames = (mCpuOverflowActive && overflowWantExit) ? (mCpuOverflowUnderFrames + 1u) : 0u;

            const bool prevOverflow = mCpuOverflowActive;
            if (mCpuOverflowFramesSinceChange >= mCfg.cpuOverflowMinDwellFrames)
            {
                if (!mCpuOverflowActive && mCpuOverflowOverFrames >= mCfg.cpuOverflowConfirmOverFrames)
                {
                    mCpuOverflowActive = true;
                }
                else if (mCpuOverflowActive && mCpuOverflowUnderFrames >= mCfg.cpuOverflowConfirmUnderFrames)
                {
                    mCpuOverflowActive = false;
                }
            }
            if (mCpuOverflowActive != prevOverflow)
            {
                cpuChanged = true;
                mCpuOverflowFramesSinceChange = 0u;
                mCpuOverflowOverFrames = 0u;
                mCpuOverflowUnderFrames = 0u;
            }
            const std::uint32_t effectiveSeatCap = mCpuOverflowActive
                ? std::min(mGpuSeatCap, mCfg.cpuOverflowSeatFloor)
                : mGpuSeatCap;

            return SplitCrowdRegulatorDecision{
                effectiveSeatCap,
                mGpuProxyLodBias,
                mCpuCadenceLevel,
                gpuChanged,
                cpuChanged,
                mGpuEmaMs,
                mCpuEmaMs,
                gpuP,
                cpuP};
        }

        std::uint32_t gpuSeatCap() const noexcept { return mGpuSeatCap; }
        std::uint8_t  gpuProxyLodBias() const noexcept { return mGpuProxyLodBias; }
        std::uint8_t  cpuCadenceLevel() const noexcept { return mCpuCadenceLevel; }

    private:
        SplitCrowdRegulatorConfig mCfg{};
        std::uint32_t mGpuSeatCap = 14u;
        std::uint8_t  mGpuProxyLodBias = 0u;
        std::uint8_t  mCpuCadenceLevel = 0u;
        bool   mCpuOverflowActive = false;
        double mGpuEmaMs = 0.0;
        double mCpuEmaMs = 0.0;
        bool   mHasGpuSample = false;
        bool   mHasCpuSample = false;
        std::uint32_t mGpuOverFrames = 0u;
        std::uint32_t mGpuUnderFrames = 0u;
        std::uint32_t mCpuOverFrames = 0u;
        std::uint32_t mCpuUnderFrames = 0u;
        std::uint32_t mCpuOverflowOverFrames = 0u;
        std::uint32_t mCpuOverflowUnderFrames = 0u;
        std::uint32_t mGpuFramesSinceChange = 90u;
        std::uint32_t mCpuFramesSinceChange = 60u;
        std::uint32_t mCpuOverflowFramesSinceChange = 120u;
    };
} // namespace firedodo_d3d12_split_crowd_regulator
